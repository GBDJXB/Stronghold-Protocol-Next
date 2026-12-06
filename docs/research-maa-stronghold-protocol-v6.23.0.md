# MAA v6.23.0「卫戍协议·规程」自动对局核心策略精读报告

> 研究日期：2026-11-21。研究对象：`MaaAssistantArknights` 标签 `v6.23.0`（`rel.json:29` `"tag_name": "v6.23.0"`，发布于 2026-11-21）中随 PR [#19325](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/19325) 落地的「刷角标（完整通关）」实现。
> 本文档是**实现精读**，回答"它是怎么写的"；面向策略制定的姊妹篇是 [research-stronghold-protocol-strategy-reference.md](research-stronghold-protocol-strategy-reference.md)，回答"这套实现对我们的策略设计意味着什么"。
> 主要证据文件：`src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp`（3426 行，下称 `cpp`）、`StrongholdProtocolTaskPlugin.h`（293 行，下称 `h`）、`StrongholdTierMatcher.cpp`（126 行，下称 `tier`）。
> 配套只读参考：`src/MaaCore/Task/Interface/StrongholdProtocolTask.cpp`、`src/MaaCore/Config/StrongholdProtocol/*`、`resource/stronghold_protocol/regulation/*.json`、`resource/tasks/StrongholdProtocol/StrongholdProtocol.json`。
>
> 全部行号证据来自 `v6.23.0` 标签的原始文件，均为**一手**来源（上游仓库源码）。游戏玩法规则不属本文档范围，其中涉及的规则性描述均在姊妹篇按一手/二手分级标注。
>
> 本报告只读分析，未修改任何被分析的代码，也未提交任何实现。源码镜像位于本机临时目录（Git Bash `/tmp/maa`），不入库。

## 总览

这套 AI 是**规则驱动的状态机 + 若干一维字典序打分器**，不是带评估函数的策略器。全局只有 14 个硬编码场景、一张 `switch` 分派表（`cpp:131-190`），决策全部由 `std::tuple` 字典序比较（`cpp:1456`、`cpp:1514`、`cpp:1682`）与固定角色权重 `3/2/1/0/-1`（`cpp:262-278`）决定，没有任何前瞻、模拟、价值估计或对手建模；唯一"学习"成分是读角标通过次数以跳过已达标策略（`cpp:714`）。

---

## 1. 状态机骨架：插件如何驱动一局

### 1.1 注册与钩子

插件本身不注册事件回调，而是通过 `AbstractTaskPlugin` 的 `verify()` 被挂在一条 `ProcessTask` 链上，只在特定子任务启动时接管整个流程：

```cpp
// cpp:53-61
bool StrongholdProtocolTaskPlugin::verify(AsstMsg msg, const json::value& details) const
{
    if (msg != AsstMsg::SubTaskStart || details.get("subtask", std::string()) != "ProcessTask") {
        return false;
    }
    const std::string& task = details.get("details", "task", "");
    return task == "StrongholdProtocol@Farm@Begin";
}
```

挂载点与参数入口（`Interface/StrongholdProtocolTask.cpp`）：

```cpp
// Interface/StrongholdProtocolTask.cpp:13
m_plugin_ptr = m_stronghold_task_ptr->register_plugin<StrongholdProtocolTaskPlugin>();
// Interface/StrongholdProtocolTask.cpp:63-64
m_stronghold_task_ptr->set_tasks({ "StrongholdProtocol@Farm@Begin" });
m_plugin_ptr->set_target(target).set_runs(runs).set_attempts(attempts);
```

`StrongholdProtocol@Farm@Begin` 是 `JustReturn + DoNothing`、`next: []`（`StrongholdProtocol.json` 该条 doc），即插件在 `SubTaskStart` 里同步跑完全部对局，返回后链路无事可做 —— 整个一局流程由 `_run()` 独占。

### 1.2 主循环

```cpp
// cpp:94
while (!need_exit() && m_cleared < m_runs && (m_attempts <= 0 || m_attempted < m_attempts)) {
    ...
    const auto image = ctrler()->get_image();
    Scene scene = detect_scene(image);          // cpp:110
    ...
    switch (scene) { ... }                      // cpp:131-190
    sleep(400);                                 // cpp:194
}
```

### 1.3 场景枚举（14 项）

`h:33-49`：`Navigate / StartSimulation / StrategySelect / ConfirmInfo / CustomSquad / BountySelect / RoundPrepare / ConfirmPopup / Settlement / Reconnect / BattleTimeout / Battle / Transition / Unknown`。

### 1.4 `detect_scene` 的识别顺序（判定优先级很关键）

`cpp:199-247`，严格按顺序短路，前 6 条是"抢先判定"，因为弹窗会露出背景按钮：

```cpp
// cpp:206-246（节选）
if (has("ReturnHome"))                     return Scene::Settlement;
if (has("BountyTitle"))                    return has("BountyMiddleCard") ? Scene::BountySelect : Scene::Unknown;
if (has("ConfirmReadyOcr"))                return Scene::ConfirmPopup;
if (has("BattleTimeout"))                  return has("BattleTimeoutConfirm") ? Scene::BattleTimeout : Scene::Unknown;
const bool squad_button = has("CustomOpersConfirm");
const bool info_button  = has("Nav@ReadyScreen");
if (squad_button || info_button) {
    if (squad_button && has("CustomSquadTitle")) return Scene::CustomSquad;
    return info_button && has("ConfirmInfo") ? Scene::ConfirmInfo : Scene::Unknown;
}
if (has("SPRConfirmSelect") || has("SPAConfirmSelect") || has("Goliath"))
    return has("StrategyTitle") ? Scene::StrategySelect : Scene::Unknown;
if (has("ReadyButton"))                    return Scene::RoundPrepare;
if (has("ReconnectAvailable"))             return has("Reconnect") ? Scene::Reconnect : Scene::Unknown;
if (has("Nav@EnterQuickly"))               return Scene::Navigate;
if (has("Nav@StartSimulation"))            return Scene::StartSimulation;
if (has("SimulationHud"))
    return has("BattleRound") || has("BattleInspect") || has("BattleDetailsOpen") ? Scene::Battle : Scene::Transition;
return has("SimulationLoading") ? Scene::Transition : Scene::Unknown;
```

实现手段是 `PipelineAnalyzer` 逐任务试探（`cpp:201-205`），每个场景靠"模板命中 + 局部文字"双条件，避免单模板误判（`h:16` 注释："场景识别使用按钮模板和局部文字"）。

### 1.5 每场景的处理入口函数

| 场景 | 处理入口 | 证据 |
|---|---|---|
| `Navigate` 活动主界面 | `ProcessTask("StrongholdProtocol@Nav")` | `cpp:134` |
| `StartSimulation` 极速模拟 | `ProcessTask("StrongholdProtocol@Nav@StartSimulation")` | `cpp:137` |
| `BountySelect` 悬赏三选一 | `ProcessTask("StrongholdProtocol@BountyTitle")`，retry 1 | `cpp:140` |
| `ConfirmInfo` 确认本局信息 | `click_template("StrongholdProtocol@Nav@ReadyScreen")` | `cpp:149` |
| `StrategySelect` 策略网格 | `pick_strategy(scene)` | `cpp:119`（**在 switch 之前**特判） |
| `CustomSquad` 自选编队 | `pick_squad(board)` | `cpp:153` |
| `RoundPrepare` 回合休整 | `prep_phase(board)` | `cpp:157` |
| `ConfirmPopup` 准备确认弹窗 | `handle_popups()` | `cpp:165` |
| `Settlement` 结算 | `handle_settlement(board)` | `cpp:169` |
| `Reconnect` 断线 | `ProcessTask("StrongholdProtocol@ReconnectAvailable")` retry 0 | `cpp:143` |
| `BattleTimeout` | `ProcessTask("StrongholdProtocol@BattleTimeout")` retry 0 | `cpp:146` |
| `Battle` | `sleep(800); continue;` 纯等待 | `cpp:173-175` |
| `Transition` | `sleep(500); continue;` | `cpp:176-178` |
| `Unknown` | 30 s 内仍看不到活动界面则退出 | `cpp:179-187` |

`StrategySelect` 之所以前置，是因为 `pick_strategy` 会顺便把"确认选策略后进入的下一场景"回填到 `scene` 变量，同一轮直接处理该页：

```cpp
// cpp:117-129
if (scene == Scene::StrategySelect) {
    // 确认策略时已识别出下一页，同一轮直接处理该页，操作本身仍使用新截图。
    const auto result = pick_strategy(scene);
    if (need_exit() || result == StrategyResult::IncompleteScan) return false;
    if (result == StrategyResult::AllCompleted) {
        auto info = basic_info_with_what("StrongholdStrategiesCompleted");
        info["details"]["target"] = m_target;
        callback(AsstMsg::SubTaskExtraInfo, info);
        return true;               // 全部达标 → 整个任务正常结束
    }
    progressed = true;
}
```

### 1.6 完整对局阶段序列

```
[活动主界面 Navigate]
  → @Nav 链：点击「极速模拟」→ 点击「开始模拟」→ 点击「准备就绪」(=StartSimulation / ConfirmInfo)
  → [策略选择页 StrategySelect]  pick_strategy()：扫描网格 → 点开详情 → 读名字+通过次数 → 选中未达标者 → 点「确认选择」
  → [自选编队页 CustomSquad]    pick_squad()：V/VI 两排各点最多 2 人 → 点确认
      ↳ 或 [悬赏决策页 BountySelect]：ProcessTask 连点 悬赏决策 → 中间卡 → 确认选择
  → ═══ 回合循环 ═══
     [回合休整 RoundPrepare] prep_phase()：
        开局买卖 → 升级商店 → 余钱买干员 → 满级后刷新买 V/VI → 部署备战席 → 点「准备就绪」
          → [ConfirmPopup] handle_popups()（确认准备 / 资金将在 / 临时整备区溢出提示）
          → [Transition 载入] → [Battle 战斗中] → 回到 RoundPrepare（下一回合）
  → [结算 Settlement]  handle_settlement()：读「模拟完成 / 模拟中断」→ 计数 → 点「返回主页」
  → 回到 [活动主界面]，board 状态整体重置（cpp:3421）
```

`RoundPrepare` 内部自身也是一个回合内的小状态机，见第 7 节。

---

## 2. 策略/角标目标选择

### 2.1 目标定义：`m_target ∈ {3, 6}`

```cpp
// h:282-284
int m_target = 3;   // 3 = 金色角标，6 = 彩色角标
int m_runs = 60;    // 目标通关局数
int m_attempts = 0; // 总局数上限（胜负都算），0 = 不限
```
```cpp
// Interface/StrongholdProtocolTask.cpp:47-51
const int target = params.get("target", 3);
if (target != 3 && target != 6) { ... return false; }
```

即"金标 3 次 / 彩标 6 次"就是策略的通关次数阈值，没有中间档。

### 2.2 角标识别：两条独立通道

**通道 A：卡片上的标记模板（快速定位 + 快速判达标）**

```cpp
// cpp:498-518
const auto match_markers = [&](const char* name, bool meets_target) {
    ...
    MultiMatcher matcher(img);
    matcher.set_task_info(task);
    if (const auto hits = matcher.analyze()) {
        for (const auto& hit : *hits) {
            const Rect cell = hit.rect.move(task->rect_move);
            evidence.emplace_back(cell.x + cell.width / 2.0, cell.y + cell.height / 2.0);
            if (meets_target) completed.emplace_back(cell);   // 直接判定"已达标"
        }
    }
};
match_markers("StrongholdProtocol@StrategyNewMarker", false);
match_markers("StrongholdProtocol@StrategyGoldMarker", m_target <= 3);
match_markers("StrongholdProtocol@StrategyColorMarker", true);
match_markers("StrongholdProtocol@StrategyDisabledMarker", false);
```

`StrongholdProtocol.json` 明确：`StrategyGoldMarker` = "金色通关标记对应已通过 3 次的策略卡"，`StrategyColorMarker` = "彩色通关标记对应已通过 6 次的策略卡"。所以 `target=3` 时金标即算完成；`target=6` 时金标只作为"卡位证据"，必须点开读真实次数。

**通道 B：点开详情读「名字 + 通过次数」**

```cpp
// cpp:311-342
static std::optional<int> read_strategy_passed(const cv::Mat& panel)
{
    OCRer count(panel);
    count.set_task_info("StrongholdProtocol@StrategyPassed");
    ...
    for (const auto& row : *rows) {
        std::string_view digits = row.text;
        if (digits.starts_with('#')) {        // 通过标记归一为 '#'
            if (marked) return std::nullopt;
            marked = true;
            digits.remove_prefix(1);
        }
        ...
        if (passed || digits.size() > 2 || !utils::chars_to_number<int, true>(digits, value))
            return std::nullopt;
        passed = value;
    }
    return marked ? passed : std::nullopt;    // 没有 '#' 标记就视为"未知"，不是 0
}
```
OCR 归一表把圈码 ①②③… 转数字、`^.*通过` 转 `#`、其余非 `#0-9` 删除（`StrongholdProtocol.json` `StrategyPassed.ocrReplace`）。读不清返回 `nullopt` 而不是 0 —— 这是"宁可放弃本轮扫描也不误判"的关键设计。

### 2.3 「尚未达标」的判定与防重复刷

三层过滤，任一命中即跳过该卡：

```cpp
// 第一层：卡片标记已达标 → 整格跳过（连点都不点）
// cpp:666-668
if (std::ranges::any_of(completed, [&](const Rect& cell) { return cell.include(pt); })) {
    continue;
}
```
```cpp
// 第二层：本轮已试过的策略名 → 跳过
// cpp:710-713
if (std::ranges::find(tried, strategy_name) != tried.end()) continue;
tried.emplace_back(strategy_name);
```
```cpp
// 第三层：详情读数 >= 目标 → 跳过（不点确认）
// cpp:714-716
if (passed >= m_target) {
    continue;
}
```

只有三层全过才点「确认选择」（`cpp:718-724`），并且必须验证真的进入了下一场景才算选中：

```cpp
// cpp:726-745
Scene scene = Scene::Unknown;
for (int attempt = 0; attempt < 12; ++attempt) {
    if (!sleep(200)) return StrategyResult::IncompleteScan;
    scene = detect_scene(ctrler()->get_image());
    if ((scene == Scene::CustomSquad || scene == Scene::BountySelect ||
         scene == Scene::ConfirmInfo || scene == Scene::RoundPrepare) && !need_exit()) {
        next_scene = scene;
        m_current_strategy = strategy_name;                    // 记录本局用的策略名
        ...
        callback(AsstMsg::SubTaskExtraInfo, info);             // 上报 name/passed/target
        return StrategyResult::Selected;
    }
}
```

### 2.4 排序与优先级：没有优先级表，就是"列表顺序"

这是本次考古最重要的负面发现：**策略选择没有任何打分、权重或偏好表**。候选格按 `(y, x)` 排序后取第一个未达标的：

```cpp
// cpp:589
std::ranges::sort(cells, [](const Point& a, const Point& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
// cpp:662  从左上到右下依次尝试，第一个通过三层过滤的就被选中并 return
for (const auto& pt : cells) { ... }
```

也就是说策略优先级 = 游戏内网格的显示顺序（左上优先），玩家无法通过配置干预。`resource/stronghold_protocol/regulation/purchase.json` 里也没有任何策略相关字段（只有 `priority/squad/substitutes/forms/squad_blacklist`，见第 3 节）。

### 2.5 网格定位与滚动（工程量大头）

- 滚动条滑块按 HSV 灰白长条 + 轮廓面积比定位（`cpp:353-376`），两种布局列心 `columns: [453,593,722,733,862,873,1002,1142]`（`strategy_grid.json:23`）。
- 卡位有三重证据：立绘亮像素块（`cpp:478-496`）、标记模板 `rectMove` 投影（`cpp:498-518`）、卡框左右边框相对亮度差（`cpp:382-461`）。
- 证据去重：列心吸附 45 px（`cpp:525-530`）、半径 40 px 去重（`cpp:532-537`）、行聚类 y 容差 35（`cpp:554`）、单证据行吸附阈值收紧到 25（`cpp:570`）。
- 翻页：连续翻 8 页上限 `max_pages = 8`（`cpp:613`）；翻页后做滑块位移与上页底带模板匹配双重校验（`cpp:769-801`），校验不过就 `verified = false`。

**"全部达标"必须可证明**：只有当滑块到底且 `verified` 为真（本页每张卡框都核对过）才返回 `AllCompleted`，否则返回 `IncompleteScan` 并让 `_run` 中止整个任务：

```cpp
// cpp:751-756
if (thumb && std::abs(thumb->br().y - track_bottom) <= 2) {
    if (!verified) LogWarn << "reached the end of the strategy list with unverified cards";
    return verified && !need_exit() ? StrategyResult::AllCompleted : StrategyResult::IncompleteScan;
}
```

---

## 3. 商店与购买

### 3.1 何时买

每个 `RoundPrepare` 触发一次 `prep_phase`（`cpp:157`），内部按优先级分四段，顺序固定：

| 阶段 | 触发条件 | 代码 |
|---|---|---|
| ① 开局买 2 人 | `is_opening(board, slots)` 且棋盘全空 | `cpp:1913-1964` |
| ② 升级商店（见第 7 节） | `!shop.maxed` | `cpp:1981-2059` |
| ③ 余钱买干员（`ShopPhase::Early`） | 升级结束且 `shop.gold != 0` | `cpp:2060-2076` |
| ④ 满级后刷新买 V/VI | `shop.maxed` | `cpp:2079-2144` |

```cpp
// cpp:2060-2076  阶段③：钱不跨回合，所以本回合必须花完，且只买干员
if (!shop.maxed && !upgrade_pending && shop.gold != 0) {
    // 剩余资金买干员（资金不跨回合，不买装备）
    for (const auto& card : read_shop_cards(image)) {
        image = ctrler()->get_image();
        const auto gold = read_gold(image);
        if (gold == 0) break;
        if (!card.is_oper || card.cost < 0 || (gold && card.cost > *gold)) continue;
        buy_and_deploy(board, card, ShopPhase::Early);
        ...
    }
}
```

### 3.2 买什么：优先级来源

**来源 1：`resource/stronghold_protocol/regulation/purchase.json`**

```json
// purchase.json:3-23
"squad_blacklist": ["char_2027_wang"],
"priority": [
    { "id": "char_4247_oxi" },
    { "id": "char_1050_chen3", "squad": true },
    { "id": "char_1035_wisdel", "squad": true },
    { "id": "char_1044_hsgma2", "squad": true },
    { "id": "char_4133_logos" },
    { "id": "char_4193_lemuen" },
    { "id": "char_1046_sbell2" }
],
"substitutes": [ "char_609_acguad", "char_612_accast", "char_611_acnipe", "char_617_sharp2",
                 "char_608_acpion", "char_614_acsupo", "char_615_acspec", "char_613_acmedc" ],
"forms": ["char_1037_amiya3"]
```

`priority()` 把序号转成分数"越靠前越高"，未列入返回 0：

```cpp
// Config/StrongholdProtocol/StrongholdProtocolConfig.cpp:9-15
for (size_t i = 0; i < m_purchase.priority.size(); ++i) {
    const auto& [oper, squad] = m_purchase.priority[i];
    if (name == oper->name && (!squad_only || squad)) {
        return static_cast<int>(m_purchase.priority.size() - i);   // 7,6,5,...,1
    }
}
return 0;
```

**来源 2：等阶分组 + 五维字典序打分（唯一的"购买公式"）**

```cpp
// cpp:1413-1441
enum class Group { Low, Five, Substitute, Six, SquadFive, SquadSix, Priority };

const auto rank = [&](const ShopCard& card) {
    if (card.tier > 0 && card.tier < 5)          return std::pair { Group::Low, card.tier };
    if (const int priority = StrongholdProtocol.priority(card.name))
                                                 return std::pair { Group::Priority, priority };
    if (const auto it = board.squad.find(card.name); it != board.squad.end())
        // 自选档取编队页的行等阶，卡面实测等阶另用于付费筛选和部署。
        return std::pair { it->second == 6 ? Group::SquadSix : Group::SquadFive, 0 };
    if (card.tier == 0)                          return std::pair { Group::Low, 0 };
    if (StrongholdProtocol.is_substitute(card.name))
                                                 return std::pair { Group::Substitute, 0 };
    return std::pair { card.tier == 6 ? Group::Six : Group::Five, 0 };
};
```

排序生效点（`cpp:1456-1464`）：

```cpp
const auto score = std::tuple { free,                                    // 1. 免费的先拿
                                !free || suitable,                       // 2. 买得起且有格
                                rank(card),                              // 3. 上面那个 Group 序
                                missing_medic && suitable && is_medic(card.name),  // 4. 缺医疗时医疗优先
                                copies == board.purchases.end() ? 0 : copies->second.unmerged }; // 5. 已有份数多的优先（冲三合一）
if (!best || score > best_score) { best = card; best_score = score; }
```

**Group 的隐含强度榜（低→高）**：`Low(I–IV 阶) < Five < Substitute(8 个五星替补) < Six < SquadFive(编队 V 行人选) < SquadSix(编队 VI 行人选) < Priority(7 人白名单)`。
注意 `Priority` 压过 `SquadSix`：白名单 > 编队 > 纯等阶。

### 3.3 购买资格闸门 `can_buy_card`

```cpp
// cpp:1251-1284
if (phase == ShopPhase::PromotionReward) return true;                 // 免费赠卡一律领
if (phase == ShopPhase::FillVacancy)
    return vacancy_purchase_tile(board, card, slots).has_value();
const auto role = StrongholdProtocol.get_role(card.name);
if (role == battle::Role::Unknown || role == battle::Role::Drone ||
    (phase == ShopPhase::Maxed && card.cost > 0 && card.tier < 5)) return false;   // 满级后只买 V/VI
if (card.cost > 0) {
    const auto copies = board.purchases.find(card.name);
    if (copies != board.purchases.end() && copies->second.unmerged == 2) return true;  // 差一份就三合一，无条件买
}
if (role == battle::Role::Medic) {                                    // 医疗只能"更强才买"
    const auto field = field_medic_tier(board);
    if (!improves_field_medic(field, card.tier) ||
        std::ranges::any_of(board.bench_known, [&](const auto& copy) {
            return is_medic(copy.name) && improves_field_medic(field, copy.tier); }))
        return false;
}
return phase == ShopPhase::Opening || card.cost == 0 ||
       choose_tile(board, card.name, { card.tier, false }, {}, slots).has_value();  // 必须找得到格
```

医疗的"更强"定义：

```cpp
// cpp:1246-1249
static bool improves_field_medic(std::optional<int> field, int tier)
{
    return !field || (*field > 0 && *field < 5 && tier > *field);
}
```

### 3.4 买得起 / 刷新 / 是否 reroll

- **买得起**：`card.cost > gold` 直接跳过（`cpp:1447`）；成交判据是"金币下降"（`cpp:1629-1631`）。
- **reroll（刷新）**：**仅在商店满级后**进行（`cpp:2137-2142`）：

```cpp
// cpp:2137-2142
if (gold && *gold < MinGoldToRefresh) {   // MinGoldToRefresh = 4（cpp:1469）
    break;
}
ProcessTask(*this, { "StrongholdProtocol@RefreshClick" }).run();
refreshed = true;
```
刷新循环上限 40 次（`cpp:2085`），并有"刷新无效"熔断：货架签名连续两帧不变即停（`cpp:2097-2102`）。
未满级阶段**不刷新**，只靠"买 → 下一张"线性消费。
- **余钱补空位**（`ShopPhase::FillVacancy`）只在 `0 < gold < 4` 且还有空位时启用，且偏好"近战进 path / 远程进 safe"：

```cpp
// cpp:1494-1525
if (gold <= 0 || gold >= MinGoldToRefresh || slots <= 0) return std::nullopt;
...
const bool melee = opening_front_priority(card.name) > 0;
const auto score = std::tuple { melee && tile->key.starts_with("path"),
                                !melee && tile->key.starts_with("safe"),
                                tile->key.starts_with("rear"),
                                card.tier,
                                -card.cost };
```

### 3.5 冻结/锁定：**不存在**

全文件 grep `freeze|lock|interest|economy|存钱|攒|利息|经济` 无任何命中（仅 `steady_clock` 的误匹配）。唯一的"记忆"是本回合内的 `skipped_slots`（跳过买不起/不适配的卡位，刷新后清空）：

```cpp
// cpp:2108-2112
if (!is_reward_shop(cards)) {
    std::erase_if(cards, [&](const ShopCard& c) {
        return std::ranges::any_of(skipped_slots, [&](int x) { return std::abs(c.x - x) < 30; });
    });
}
```

### 3.6 存钱/经济运营：**不存在**

没有利息、没有连败补偿、没有"留钱过回合"。相反是明确的**清零式消费**：

```cpp
// cpp:2061
// 剩余资金买干员（资金不跨回合，不买装备）
```

即：每回合把金币尽量变成"商店等级 + 干员"，因为余额不结转。

### 3.7 免费赠卡（三合一奖励）的特殊处理

```cpp
// cpp:1286-1291
static bool is_reward_shop(const std::vector<ShopCard>& cards)
{
    return std::ranges::count_if(cards, [](const ShopCard& card) {
               return card.is_oper && !card.empty && card.cost == 0;
           }) == 3;                       // 三张 0 费干员 = 升华奖励三选一
}
```

领奖是强制的，且领完立刻重扫（因为赠卡会一起消失）：

```cpp
// cpp:1707-1717
if (card.cost == 0) {
    // 领取后其他赠卡会一起消失，不能用上一张商店截图中的 0 费继续购买。
    const auto reward = promotion_reward(read_shop_cards(before), board);
    if (reward) { card = *reward; phase = ShopPhase::PromotionReward; }
    else if (phase == ShopPhase::Early || phase == ShopPhase::Opening) return PurchaseResult::Skipped;
}
```

### 3.8 购买动作的确认链（防"幻觉成交"）

```cpp
// cpp:1553-1591  第一段：点卡 → 等「资金不足」或左侧特质面板
for (int i = 0; i < 6 && !need_exit(); ++i) {
    sleep(200);
    ...
    probe.set_task_info("StrongholdProtocol@ShopNoFundsOcr");
    if (probe.analyze()) { saw_no_funds = true; break; }
    trait.set_task_info("StrongholdProtocol@ShopTraitOcr");
    if (trait.analyze()) { saw_trait = true; ... break; }
}
if (saw_no_funds) { ProcessTask(*this, { "StrongholdProtocol@PopupClose" }).run(); return PurchaseResult::Failed; }
```
```cpp
// cpp:1611-1636  第二段：点购买 → 等金币下降（≤1.5 s）
ctrler()->click(Point(card.x, task_roi("StrongholdProtocol@Roi@ShopBuyY").y));
for (int i = 0; i < 8 && !need_exit(); ++i) {
    sleep(200);
    ...
    gold1 = read_number(img, "StrongholdProtocol@ShopGoldOcr");
    if (gold0 && gold1 && *gold1 < *gold0) break;   // 降价即成交
}
```

---

## 4. 部署

### 4.1 格位表

```json
// tiles.json:2-14
"doc": "极速模拟部署格位（1280×720 拖拽视角）。path 按近战堵口顺序排列，safe 是敌人不经过的格子。rear 的首格 C7R1 在 C8R1 身后，仍会接敌，开局和后续都可使用。",
"safe": [[802,297],[810,365],[894,365],[907,439]],
"path": [[872,233],[883,297],[995,439]],
"rear": [[795,233]]
```

**3 + 4 + 1 = 8 个格位 = 上场数量上限**：

```cpp
// cpp:1876
static constexpr int MaxDeploymentSlots = 8;
```
`h:19-22` 语义：`safe` = 敌人不经过；`path` = 近战堵口顺序，首格是开局前排；`rear` = 开局前排身后、仍接敌。

### 4.2 角色分类：全局唯一的"强度权重"函数

```cpp
// cpp:262-278
static int opening_front_priority(const std::string& name)
{
    switch (StrongholdProtocol.get_role(name)) {
    case battle::Role::Tank:    return 3;
    case battle::Role::Warrior: return 2;
    case battle::Role::Pioneer: return 1;
    case battle::Role::Medic:
    case battle::Role::Unknown:
    case battle::Role::Drone:   return -1;
    default:                    return 0;      // 远程/狙击/术师/辅助/特种
    }
}
```
`> 0` 即"近战"（`melee`），`-1` 即"不可部署/特殊"。全文件所有"强弱"判断最终都回到这张 6 行 switch。

职业查表有同名多形态的消歧：`get_role` 优先用 `forms` 配置覆盖（`Config.cpp:18-45`）：
```cpp
// Config.cpp:36-45
const auto roles = BattleData.get_roles(name, true);
if (roles.size() == 1) return *roles.begin();
if (const auto oper = season_oper(name); oper && roles.contains(oper->role)) return oper->role;
return battle::Role::Unknown;
```

### 4.3 选格算法 `choose_tile`

分组尝试顺序（`cpp:2593-2601`）：

```cpp
if (auto tile = melee ? pick_group("path", tiles.path) : pick_group("safe", tiles.safe)) return tile;
if (auto tile = pick_group("rear", tiles.rear)) return tile;
if (auto tile = melee ? pick_group("safe", tiles.safe) : pick_group("path", tiles.path)) return tile;
return empty_only ? promotion_fallback : medic_swap;
```

即：**近战** path → rear → safe；**远程** safe → rear → path。全满时才考虑换人（`medic_swap`）。

前置排除（`cpp:2494-2508`）：
```cpp
if (slots < 0 || slots > MaxDeploymentSlots || role == battle::Role::Unknown || role == battle::Role::Drone)
    return std::nullopt;
...
if (field && (!*field || rank <= DeployRank { *field, field_elite })) return std::nullopt;   // 医疗不降级
```
`path0` 是"开局前排"专用格，远程（非医疗）禁用（`cpp:2520-2522`）。

### 4.4 换位/替换逻辑（同格已有人）

```cpp
// cpp:2548-2582（节选）
const DeployRank old_rank { old_tier, board.elite_tiles.contains(tile.key) };
if (old_tier <= 0 || old_role == battle::Role::Unknown || old_role == battle::Role::Drone ||
    ((rank.elite || old_rank.elite) && rank < old_rank) ||                         // 精锐必须不亏
    (old_tier >= 5 && ((!rank.elite && !old_rank.elite) || rank <= old_rank)))    // 5 阶以上只在严格更强时换
    continue;
if (old_role == battle::Role::Medic) { if (medic && field) return tile; continue; }
const bool old_melee = opening_front_priority(old_name) > 0;
if (medic) {
    // 首名医疗优先用空格。所有兼容格都满时，才换下其中等阶最低的干员。
    if (!field && (!old_melee || group != "path") && old_rank < medic_swap_rank) {
        medic_swap_rank = old_rank; medic_swap = tile;
    }
    continue;
}
if (group == "path" && melee && (!old_melee || tier >= 5)) {
    // 堵路格按接敌顺序补强。新近战接替低阶远程，高阶近战也接替低阶近战。
    return tile;
}
const bool keep_melee = group == "path" || (group == "rear" && tier < 5);
if ((!melee && old_melee && keep_melee) || (melee && !old_melee && group == "safe")) continue;
if (old_rank < weakest) { weakest = old_rank; swap = tile; }
```

`DeployRank` 是全文件唯一的复合比较键（`h:78-83`）：
```cpp
struct DeployRank { int tier = 0; bool elite = false;
                    auto operator<=>(const DeployRank&) const = default; };
```
`{tier, elite}` 字典序 —— 即"等阶 > 是否精锐/合成"。

### 4.5 干员放哪 + 面向

- 位置：来自 `choose_tile` 的 `path_i / safe_i / rear_i`，键名 = `组名 + 序号`（`cpp:2516`），并记录在 `board.occ[key]`。
- **面向：永远向右，没有方向决策**：
```cpp
// cpp:3252-3268
bool StrongholdProtocolTaskPlugin::set_facing(const Point& tile)
{
    const auto swipe = Task.get("BattleSwipeOper");
    const auto [width, height] = ctrler()->get_scale_size();
    const int distance = std::min(swipe->special_params.at(0) * height / 720, width - 1 - tile.x);
    if (distance <= 0 || !ctrler()->swipe(tile, tile + Point::right() * distance, swipe->post_delay)) return false;
    for (int i = 0; i < 10 && !need_exit(); ++i) {
        sleep(200);
        if (!has_facing_cancel(ctrler()->get_image(), tile)) return true;
    }
    ...
}
```
朝向选择界面靠"取消提示"文字是否还存在来判断（`cpp:38-51`），未关闭则把该格记入 `m_last_tile`，主循环下一拍重试（`cpp:103-109`）。

### 4.6 上场数量上限与"是否消耗名额"

上限 8（`cpp:1876`），从 HUD 读"剩余可放置数"（`cpp:3270-3278`）：

```cpp
std::optional<int> StrongholdProtocolTaskPlugin::slots_left(const cv::Mat& image) const
{
    auto value = read_number(image, "StrongholdProtocol@ShopSlotsOcr");
    if (value) return *value % 10;   // 最多 8，只取个位
    return std::nullopt;
}
```

**"补位 vs 换人"完全靠名额差值推断**（这是整套部署逻辑的核心 trick）：

```cpp
// cpp:2691-2706
BoardDrop result { std::move(after), *remaining, std::nullopt };
if (*remaining == slots) {           // 名额没变 = 换人，被换者离开
    board.pending_deploy = true;
    if (const auto old = board.occ.find(tile.key);
        old != board.occ.end() && !board.unread_level_tiles.contains(tile.key)) {
        const DeployRank old_rank { old->second.second, board.elite_tiles.contains(tile.key) };
        if (old->second.first != name || old_rank != rank) result.displaced.emplace(old->second.first, old_rank);
        board.displaced.emplace(old->second.first, old_rank);
    }
    else { board.unknown_displaced = true; ... }
}
```

### 4.7 撤退/卖出：只有"被挤下场"才卖

无主动撤退。撤离者进入 `board.displaced` 队列后被二选一处理（`cpp:2831-2832`）：

```cpp
const auto empty = replaced_medic ? std::nullopt : choose_tile(board, name, rank, {}, drop.slots, true);
const bool may_sell = replaced_medic || can_sell_displaced_non_medic(board, name, rank);
```

出售资格（保守到近乎苛刻）：
```cpp
// cpp:2738-2751
return !is_medic(name) && rank.tier > 0 && rank.tier < 5 && !rank.elite &&
       StrongholdProtocol.priority(name) == 0 &&                       // 不在白名单
       BattleData.get_all_oper_names().contains(name) &&
       !BattleData.find_first_oper(battle::Role::Drone, name) &&
       !board.unknown_displaced && board.displaced.count(name) == 1 &&
       std::ranges::count(board.bench_roster, name, &BenchSlot::name) <= 1 &&
       std::ranges::none_of(board.bench_known, [&](const auto& copy) { return copy.name == name; }) &&
       std::ranges::none_of(board.occ, [&](const auto& entry) { return entry.second.first == name; });
```
即：只有"低阶、非精锐、不在强度榜、场上和席上都不再有同名副本"的替身才会被卖。

### 4.8 升级/合成同名干员（forms / promotions）

- **合成（三合一升精锐）**：不是主动操作，而是买第 3 份同名时游戏自动合成，插件负责记账并定位"精锐落在哪一格"：

```cpp
// cpp:1306-1351（节选）
auto& copies = board.purchases.at(card.name);
++copies.promotions;
copies.unmerged = std::max(0, copies.unmerged - 3);
...
if (previous_elites_located && board.unconfirmed_tiles.empty() && !board.unknown_displaced && count <= 2 && slots_freed) {
    if (*slots_freed == count) { for (const auto& key : materials) { board.occ.erase(key); board.promotion_tiles.erase(key); } }
    else if (count == 1 && *slots_freed == 0) { board.elite_tiles.emplace(materials.front()); ... return; }
    else if (count == 2 && *slots_freed == 1) {                       // 两格只腾一个名额 → 靠名额变化反推
        board.promotion_partners[materials[0]] = materials[1];
        board.promotion_partners[materials[1]] = materials[0];
        return;
    }
}
```

- **forms**：注意 `purchase.json` 的 `forms` **不是**"变身/合成形态"，而是"本赛季同名干员该用哪个职业与星级"（`purchase.json:2`: "forms 指定本赛季采用的同名干员形态"；实现见 `Config.cpp:18-45`，只被 `get_role` / `is_six_star` 使用）。
- **精锐判定**：同一 LV 在不同活动等阶可能是普通或精锐，靠 `DragInitialLevels` / `DragEliteLevels` 两张按 I–VI 排列的 LV 文本表比对（`cpp:1373-1399`）：

```cpp
if (rows->front().text == elite->text[index])   return true;
if (rows->front().text == initial->text[index]) return false;
return std::nullopt;
```

### 4.9 备战席处理

- 定位方式：**不是固定扫点**，而是按"头顶深色等阶方牌"检测，按压点 = 方牌左上角 + `Roi@BenchPressOffset`，并按 x 从右往左排（小人从台面右端起占）：

```cpp
// cpp:3342-3354
for (const auto& badge : detect_bench_badges(image)) {
    const Point pt { badge.x + press.x, badge.y + press.y };
    opers.emplace_back(pt);
}
std::ranges::sort(opers, [](const Point& a, const Point& b) { return a.x > b.x; });
```
- 身份识别靠"点开详情面板"（`inspect_bench`，`cpp:2205-2242`），读完必须点顶部提示收起并**验证席位布局与之前逐点一致**才允许继续用原布局操作，否则置 `m_bench_shop_unconfirmed = true` 熔断本轮（`cpp:2229-2236`）。
- 同名多份的择优部署：`ordered_bench` 按 `{tier, elite}` 降序，仅在"可能有精锐"时才逐席点开（成本保护，`cpp:2339-2373`）。

---

## 5. 道具（装备/物品）使用策略

### 5.1 结论：道具系统**未被建模**

- **商店层**：装备/道具卡永不购买。
```cpp
// cpp:1447
if (!card.is_oper || card.empty || card.cost < 0 || card.cost > gold || (!free && card.tier < 5)) continue;
```
```cpp
// cpp:2061
// 剩余资金买干员（资金不跨回合，不买装备）
```
- **场上/席上层**：道具与召唤物被识别为"空名字身份"，然后**仅当作可部署单位**处理，没有类型分支。

```cpp
// cpp:2298-2337（read_bench_identity，节选）
const auto role = StrongholdProtocol.get_role(name);
if (role == battle::Role::Drone ||
    (!BattleData.get_all_oper_names().contains(name) && BattleData.find_first_oper(battle::Role::Drone, name))) {
    return BenchIdentity {};        // 空名字 = 已辨认为装备或召唤物
}
...
if (!oper_tab || role == battle::Role::Unknown) {       // 无「干员」标签 → 物件
    if (check_unreadable && !best.rect.empty()) {
        RegionOCRer item(image);
        item.set_task_info("StrongholdProtocol@BenchQuotedItemName");   // 识别带引号的物件名
        if (item.analyze()) return BenchIdentity {};
    }
    return std::nullopt;
}
```

```cpp
// cpp:3176-3186  空名字身份直接进可部署候选
const auto& name = slot.name;
if (name && (name->empty() ||
             (slot.rank && !board.unknown_displaced && !board.displaced.contains(*name) &&
              !choose_tile(board, *name, *slot.rank, {}, slots.value_or(-1), slot.level_unread)))) {
    ...
    continue;
}
candidates.emplace_back(slot.point);
```

### 5.2 最接近"道具给谁"的逻辑：医疗优先

全文件唯一带"给某个角色特殊待遇"的机制是医疗：

```cpp
// cpp:3084-3122（deploy_bench_medic 节选）
const auto field = field_medic_tier(board);
const bool known_medic = std::ranges::any_of(board.bench_known, [](const auto& copy) { return is_medic(copy.name); });
if (field && !known_medic && board.promotion_tiles.empty()) return false;
...
if (deploy_from_bench(board, slot, {}, 0, {}, {}, &name, true)) return true;
```

并且给"首个医疗"保留最后一个可用位置：
```cpp
// cpp:1799-1804
if (!is_medic(card.name) && !field_medic_tier(board) &&
    std::ranges::any_of(board.bench_known, [](const auto& copy) { return is_medic(copy.name); })) {
    // 给待部署的首名医疗保留最后一个可用位置，回合末按面板身份依次部署。
    board.pending_deploy = true;
    return true;
}
```

**即：没有任何"何时用道具、用给谁"的策略分支存在。** 这是 MAA 侧的明确空白。

---

## 6. 盟约/契约（covenant / alliance）选择

### 6.1 代码里 "pact" 只是"这是干员卡"的标签

商店卡牌 OCR 会把含汉字的行归一为 `pact`（`StrongholdProtocol.json` `ShopCardsOcr.ocrReplace`: `["^.*[一-鿿].*$", "pact"]`，doc 说明"国服盟约标签至少含一个汉字"），插件用它来判断该卡是不是干员：

```cpp
// cpp:1183-1186
if (cy >= pact_lo && cy <= pact_hi && tr.text == "pact") {
    card.is_oper = true;
    continue;
}
```
```cpp
// cpp:1209
card.is_oper = card.is_oper && !card.empty;
```

因此 **"盟约"在这里不是可选策略，只是卡面的一种阵营标签**，且只用于布尔判定：无打分、无优先级表、无白名单。

### 6.2 真正的「盟约」是第 2 期主题，且被硬编码为"空跑"

```cpp
// Interface/StrongholdProtocolTask.h:13-14
static constexpr std::string_view Regulation = "Regulation"; // 规程（第 3 期）
static constexpr std::string_view Alliance = "Alliance";     // 盟约（第 2 期）
```
```cpp
// Interface/StrongholdProtocolTask.cpp:35-45
const std::string theme = params.get("theme", std::string(StrongholdProtocolTheme::Regulation));
if (theme == StrongholdProtocolTheme::Alliance) {
    // 盟约（第 2 期）当前未开放，空跑结束（同生息演算沙中之火）
    LogInfo << __FUNCTION__ << "theme" << theme << "is not available";
    m_stronghold_task_ptr->set_tasks({ "Stop" });
    return true;
}
if (theme != StrongholdProtocolTheme::Regulation) { ... return false; }
```

**"第 2 期盟约为何空跑"的答案**：不是策略缺失，而是 `Alliance` 分支直接下发 `Stop` 任务、插件根本不会被挂载 —— 开发者在接口层显式禁用，理由注释为"当前未开放"。
残留痕迹：`StrongholdProtocol@SPAConfirmSelect` 的 doc 是"策略选择页确认按钮（盟约），仅用于场景判定"（`StrongholdProtocol.json`），说明盟约页的按钮模板仍保留在场景识别里（`cpp:227`），但没有任何盟约专属逻辑。

---

## 7. 升本/升级（商店等级）策略

### 7.1 唯一判据：**金币够就升，一直升到买不起或满级**

```cpp
// cpp:2025-2059（节选）
for (int i = 0; i < 8 && button && !shop.maxed && !need_exit(); ++i) {
    if (shop.gold && shop.upgrade_cost && *shop.gold < *shop.upgrade_cost) break;    // 唯一否决条件
    const ShopInfo before = shop;
    const int old_level = level(*button);
    ProcessTask confirm(*this, { "StrongholdProtocol@UpgradeConfirmClick" });
    if (button->text == "confirm") confirm.set_reusable_image(image);
    else if (button->text != "upgrade" || !ctrler()->click(button->rect)) break;
    upgrade_pending = true;
    if (!confirm.set_task_delay(150).set_retry_times(4).run()) break;
    for (int retry = 0; retry < 2 && !need_exit(); ++retry) {
        button = settled_button(true);
        shop = read_shop(image, board);
        if (!button || shop.maxed) break;
        if ((before.gold && shop.gold && *shop.gold < *before.gold) ||
            (before.upgrade_cost && shop.upgrade_cost && *shop.upgrade_cost != *before.upgrade_cost) ||
            (old_level > 0 && level(*button) > old_level)) {        // 三重成功判据
            upgrade_pending = false;
            LogInfo << "shop upgraded, gold" << before.gold.value_or(-1) << "->" << shop.gold.value_or(-1);
            break;
        }
    }
    if (upgrade_pending) break;
}
```

### 7.2 明确的否定发现

- **不看回合数**：没有"第 N 回合停止升本"的规则，`round` 只用于检测"本回合是否已处理"（`cpp:1896`）与日志。
- **不看血量**：全文件无 HP 读取（见第 8 节）。
- **不看棋盘强弱**：升完才买人，顺序固定（`cpp:1981` → `cpp:2060`）。
- 因此实际行为是"**优先把每回合的钱灌进商店等级，剩余才买干员**"，是一种极端贪心的科技优先打法，且因为"资金不跨回合"，升级永远不会被储蓄打断。
- 满级后按钮位置会被缓存，本局不再重读：

```cpp
// cpp:971-976
if (board.maxed_shop_x) { info.maxed = true; info.upgrade_x = board.maxed_shop_x; m_upgrade_x = info.upgrade_x; return info; }
```

---

## 8. 经济与回合：读数、胜负、退出

### 8.1 金币

```cpp
// cpp:945-964
std::optional<int> StrongholdProtocolTaskPlugin::read_gold(const cv::Mat& image)
{
    // 读失败换新截图重试，并用加宽识别框兜底；仍失败返回 nullopt（未知，不是 0）
    constexpr int tries = 3;
    for (int attempt = 0; attempt < tries && !need_exit(); ++attempt) {
        const cv::Mat img = attempt == 0 ? image : ctrler()->get_image();
        auto gold = read_number(img, "StrongholdProtocol@ShopGoldOcr");
        if (!gold) gold = read_number(img, "StrongholdProtocol@ShopGoldWideOcr");
        if (gold && *gold >= 0 && *gold <= 99) return gold;      // 合法域 0..99
        if (attempt + 1 < tries) sleep(400);
    }
    LogWarn << __FUNCTION__ << "gold unreadable, treated as unknown";
    return std::nullopt;
}
```
"未知 ≠ 0"是整个经济逻辑的基石（后续所有 `if (gold && ...)` 都以此决定是否敢花钱）。

数字 OCR 还有一层纠错表串联（否则 `[^\d]` 会把 O→0 的纠正直接删掉）：

```cpp
// cpp:918-937
// 任务自身的 [^\d] 剔除表会整体覆盖 baseTask NumberOcrReplace 的纠错表（baseTask 不合并数组），
// 串联回纠错表让 O→0、l→1 等误识别先纠正再剔除，而不是被删掉
```

### 8.2 血量/生命：**完全没有**

对 `hp|生命|血量|blood|life` 的全文检索无任何命中（`cpp` 中仅有 `BenchPressOffset` 里的 "press" 偶然匹配）。基地血量、干员血量均未读取，因此"血量低就放弃/加倍运营"这类策略不存在。

### 8.3 回合数

```cpp
// cpp:1889-1902
auto shop = read_shop(image, board);
int round = shop.round.value_or(-1);
if (round < 0) {
    // 回合号识别失败：按已完成回合 +1 推进（首回合保底为 1），不因失败卡死在同一回合
    round = std::max(1, board.round_done + 1);
}
if (round == board.round_done) {
    // 本回合已处理但仍停在准备界面：说明上次「准备就绪」未生效，
    // 需再点一次确认才能推进，否则死循环在同一回合
    ProcessTask(*this, { "StrongholdProtocol@ReadyClick" }).run();
    handle_popups();
    return true;
}
```
`round` **不参与任何决策**，只用于判定"是否新回合 + 幂等保护"。

### 8.4 胜负判定

```cpp
// cpp:3370-3398
OCRer result(image);
result.set_task_info("StrongholdProtocol@SettlementResultOcr");
if (auto rows = result.analyze(); rows && !rows->empty()) {
    const auto& title = rows->front().text;
    if (title == "cleared" || title == "interrupted") {     // 「模拟完成」 / 「模拟中断」
        outcome = title == "cleared";
        break;
    }
}
if (!outcome.has_value()) { ...; return false; }            // 读不出 → 整个任务失败退出
const bool cleared = *outcome;
m_settlement_counted = true;
++m_attempted;
if (cleared) ++m_cleared;
```
OCR 归一：`^模拟完$|^.*模拟完成.*$` → `cleared`，`^.*模拟中断.*$` → `interrupted`（`StrongholdProtocol.json`，doc 说明"出字动画中可能只显示前三个字"）。

### 8.5 何时放弃本局 / 何时算通关

- **没有主动放弃、投降或重开逻辑**。一局只能靠打到结算自然结束；代码里不存在"这局废了，重投"的分支。
- **单局通关** = 结算标题 `cleared`。
- **任务级通关** = `m_cleared` 达到 `m_runs`（默认 60 局，`h:283`）**或** 所有策略都达到 `m_target`（`cpp:123-128` 的 `AllCompleted` 提前 `return true`）。
- 注意 `m_runs` 是"**通关局数**"而非"总局数"；失败局由 `m_attempts` 单独限量。

### 8.6 attempts / runs / target 如何参与循环

```cpp
// Interface/StrongholdProtocolTask.cpp:47-61（校验）
const int target = params.get("target", 3);
if (target != 3 && target != 6) return false;
const int runs = params.get("runs", 60);
if (runs <= 0) return false;
const int attempts = params.get("attempts", 0);
if (attempts < 0) return false;
```
```cpp
// cpp:94（唯一循环条件）
while (!need_exit() && m_cleared < m_runs && (m_attempts <= 0 || m_attempted < m_attempts)) {
```
三个参数的分工：
| 参数 | 默认 | 语义 | 计数点 |
|---|---|---|---|
| `target` | 3 | 策略角标目标次数（3=金，6=彩） | 只在 `pick_strategy` 与标记判定中使用（`cpp:516-517`, `cpp:714`） |
| `runs` | 60 | 需要 **cleared** 的局数 | `cleared` 时 `++m_cleared`（`cpp:3396-3398`） |
| `attempts` | 0（不限） | 总对局数上限，胜负都算 | 每次结算 `++m_attempted`（`cpp:3395`） |

---

## 9. 失败与健壮性策略

### 9.1 两级超时（全局仅此两处硬超时）

```cpp
// cpp:88-99
// 选定策略、推进到新回合或结算时刷新进度，战斗和过场保留原来的计时。
constexpr auto stall_timeout = std::chrono::minutes(10);
// 连续看不到活动界面时提前停止。
constexpr auto leave_timeout = std::chrono::seconds(30);
...
if (std::chrono::steady_clock::now() - last_progress > stall_timeout) {
    save_img(utils::path("debug") / utils::path("stronghold"), false);
    LogError << __FUNCTION__ << "no progress for" << stall_timeout.count() << "minutes, task stopped";
    return false;
}
```
```cpp
// cpp:179-187
case Scene::Unknown:
    if (std::chrono::steady_clock::now() - last_in_garrison > leave_timeout) {
        save_img(...); LogError << ...; return false;
    }
    sleep(500); continue;
```
`last_progress` 只在"真的推进了"时刷新（`cpp:191-193`）；`last_in_garrison` 在每次识别到非 Unknown 场景时刷新（`cpp:111-113`）。

### 9.2 识别失败的全部兜底手段

| 场景 | 兜底策略 | 证据 |
|---|---|---|
| 金币读不出 | 3 次重试（换新截图） + 宽 ROI 二次读 → 仍失败按"未知"处理 | `cpp:945-964` |
| 回合号读不出 | `round_done + 1` 推进，首回合保底 1 | `cpp:1891-1895` |
| 名额读不出 | `% 10` 取个位；部署后读数不符则按 `specialParams` 次数重取 | `cpp:3270-3278`, `cpp:2660-2669` |
| 商店卡漏检 | 用上一次确认的卡位 + 全名位移修正；费用/方牌都漏时单独重读费用 | `cpp:1134-1157`, `cpp:1203-1205` |
| 费用为 0 存疑 | 若同货架有付费卡且非赠卡店，单独的 0 必须补读 | `cpp:1214-1224` |
| 新买入干员席位找不到 | 用前后落差分块（最大内接正方形）定位新增方牌 | `cpp:3280-3340` |
| 策略页滚动位移 | 滑块位移 + 上页底带 `matchTemplate` 双重校验，不过则 `IncompleteScan` | `cpp:769-801`, `cpp:813-817` |
| 策略详情读不清 | 同一帧内重试 3 次（名字与次数必须同帧） | `cpp:679-705` |

### 9.3 熔断器：`m_bench_shop_unconfirmed`

"点开备战席详情后，商店布局未确认恢复"是唯一会导致**整轮放弃**的状态位（`h:288`）。它在四个关键点短路：

```cpp
// cpp:1909-1912
bool shop_changed = inspect_new_bench(board, image);
if (m_bench_shop_unconfirmed) return false;        // → _run 直接 return false 终止任务
```
```cpp
// cpp:158-160（_run 侧）
if (!prep_phase(board)) {
    LogWarn << __FUNCTION__ << "preparation stopped with unconfirmed shop layout";
    return false;
}
```
```cpp
// cpp:1972-1974, 2124-2126, 2153-2155 同样短路
```
即设计取向是"**布局不确定就不操作**"，宁可整局任务失败也不误点购买/出售。

### 9.4 不确定格位的记账（可恢复失败）

```cpp
// cpp:2682-2688
if (placement != Placement::Confirmed || !valid_capacity()) {
    // 结果不明时，原占位和本次拿起的干员都可能仍在该格。后续选格须避开它。
    board.unconfirmed_tiles[tile.key] = name;
    board.unknown_displaced = true;
    board.pending_deploy = true;
    ...
    return std::nullopt;
}
```
后续 `choose_tile` 会跳过 `unconfirmed_tiles` 中的键（`cpp:2517`），回合末统一重扫核销。

### 9.5 "手势已发出即核销"原则（防重复计数）

```cpp
// cpp:2796-2806
// 发出手势就核销退场记录。原席是否还在由下次方牌检测确认，其他席位的身份仍然有效。
board.displaced.erase(copy);
...
const auto held = board.purchases.find(name);
if (!rank.elite && held != board.purchases.end() && held->second.unmerged > 0) {
    // 余额漏读时也不能再拿这张卡凑第三份。仍在原席的普通副本可从实物数量恢复。
    --held->second.unmerged;
}
```

### 9.6 重试/循环上限一览

| 位置 | 上限 | 证据 |
|---|---|---|
| 策略列表页数 | 8 | `cpp:613` |
| 策略详情同帧读 | 3 | `cpp:679` |
| 选策略后场景确认 | 12 × 200 ms | `cpp:727-728` |
| 开局买卖循环 | 无显式上限，靠 `while (opening.size() < 2)` + `failed_slots` | `cpp:1931` |
| 购买 probe（点卡后） | 6 × 200 ms ≈ 1.2 s | `cpp:1556` |
| 购买成交确认 | 8 × 200 ms ≈ 1.5 s | `cpp:1616` |
| 商店升级循环 | 8 | `cpp:2025` |
| 满级刷新循环 | 40 | `cpp:2085` |
| 刷新无效熔断 | 连续 2 次同签名 | `cpp:2097-2101` |
| 部署轮次 | 10 | `cpp:3150` |
| 结算标题读 | 5 × 250 ms | `cpp:3366` |
| 返回主页等待 | 20 × 400 ms = 8 s | `cpp:3413` |
| 朝向确认 | 10 × 200 ms | `cpp:3260` |

### 9.7 **没有**的东西

- 无"连败 N 局就停"的放弃阈值。
- 无"分数/收益衰减"统计，不评估单局效率。
- 无本地存档/断点续跑：`BoardState` 只在内存，结算后整体重置（`cpp:3421`）；任务崩溃后一局作废。
- 不主动投降退出，因此"烂局"会坚持打到终局。

---

## 10. 全部硬编码常量表 / 阈值 / 名单

### 10.1 代码内数值常量（`StrongholdProtocolTaskPlugin.cpp` / `.h`）

| 名称 | 值 | 含义 | 行号 |
|---|---|---|---|
| `stall_timeout` | 10 min | 无进度即整任务失败 | `cpp:89` |
| `leave_timeout` | 30 s | 连续看不到活动界面即失败 | `cpp:91` |
| `max_pages` | 8 | 策略列表最大翻页数 | `cpp:613` |
| `tries`（金币） | 3 | 金币读取次数 | `cpp:948` |
| `MinGoldToRefresh` | **4** | 余额低于此值不刷新商店 / 允许余钱补位 | `cpp:1469` |
| `MaxDeploymentSlots` | **8** | 上场/部署名额上限（= path3+safe4+rear1） | `cpp:1876` |
| `m_target` 默认 | **3** | 金标（另有 6 = 彩标） | `h:282` |
| `m_runs` 默认 | **60** | 目标通关局数 | `h:283` |
| `m_attempts` 默认 | **0** | 0 = 总局数不限 | `h:284` |
| 滚动条模板置信 | 0.6 | `matchTemplate` 位移有效阈值 | `cpp:303` |
| 列心吸附 | 45 px / 25 px | 多证据 / 单证据行 | `cpp:528`, `cpp:570` |
| 证据去重半径 | 40 px | 同卡多证据合并 | `cpp:533` |
| 行聚类容差 | 35 px | 同排证据聚合 | `cpp:554` |
| 立绘亮块过滤 | 面积≥250, 高 50–200, 宽≤260 | 排除标题条/跨卡连通/详情面板 | `cpp:492` |
| 网格最小截图 | 1280×720 | 低于则视为截图不可用 | `cpp:630` |
| 平移校验 | ≥0.8 且需高于同列基线 0.001 | 页重叠模板匹配 | `cpp:791` |
| 金币合法域 | 0–99 | 超范围视为读错 | `cpp:955` |
| 名额取个位 | `% 10` | 上限 8 | `cpp:3276` |
| 商店等级 OCR 置信 | ≥0.75 | 升级成功判据之一 | `cpp:2014` |
| 干员名 OCR 置信 | `special_params[0]`（百分比） | 名字核验 | `cpp:1577`, `cpp:2335` |
| 部署后名额容差 | `== slots` 或 `== slots-1` | 判定一次部署是否成立 | `cpp:2657-2659` |
| 满级刷新无效判断 | 连续 2 次同签名 | 防止空转 | `cpp:2097-2098` |
| 卖出后余额等待 | 1000 ms | 出售成交确认 | `cpp:2808` |
| 买入动画等待 | 600 ms | 备战席与赠卡槽同时可读 | `cpp:1637` |

### 10.2 角色权重表（唯一的"强度公式"）

```cpp
// cpp:262-278
static int opening_front_priority(const std::string& name)
{
    switch (StrongholdProtocol.get_role(name)) {
    case battle::Role::Tank:    return 3;
    case battle::Role::Warrior: return 2;
    case battle::Role::Pioneer: return 1;
    case battle::Role::Medic:
    case battle::Role::Unknown:
    case battle::Role::Drone:   return -1;
    default:                    return 0;
    }
}
```

派生规则：
- `> 0` ⇒ 近战（开局排 path0 优先、换位时保 path）
- `< 0` ⇒ 禁止部署 / 视为物件
- 医疗：`improves_field_medic` 要求 `0 < field < 5 && tier > field`（`cpp:1246-1249`）——**医疗只买到/换到 5 阶以下且严格更高阶**，5–6 阶医疗不再替换。
- `DeployRank{tier, elite}` 字典序（`h:78-83`）。

### 10.3 `purchase.json`（强度榜/名单）

| 字段 | 内容 | 行 |
|---|---|---|
| `squad_blacklist` | `char_2027_wang`（1 人） | `:3` |
| `priority`（rank 7→1） | 1. `char_4247_oxi` 2. `char_1050_chen3`(squad) 3. `char_1035_wisdel`(squad) 4. `char_1044_hsgma2`(squad) 5. `char_4133_logos` 6. `char_4193_lemuen` 7. `char_1046_sbell2` | `:4-12` |
| `substitutes`（8 个五星替补，同档） | `char_609_acguad`, `char_612_accast`, `char_611_acnipe`, `char_617_sharp2`, `char_608_acpion`, `char_614_acsupo`, `char_615_acspec`, `char_613_acmedc` | `:13-22` |
| `forms` | `char_1037_amiya3`（阿米娅本赛季形态） | `:23` |

配置校验规则（`Config.cpp:96-101`）：条目必须能在 `battle_data.json` 找到、名字非空、非 Drone/Unknown、`squad: true` 与 `substitutes` 必须是六星、且不得重复 —— 否则整份配置解析失败。

### 10.4 `tiles.json`（格位表，8 个坐标）

| 组 | 坐标 | 用途 |
|---|---|---|
| `safe` | (802,297) (810,365) (894,365) (907,439) | 敌人不经过 → 远程优先 |
| `path` | (872,233) (883,297) (995,439) | 近战堵口顺序，首格=开局前排 |
| `rear` | (795,233) | 首格在前排身后、仍接敌 |

### 10.5 `tier_badges.json`（等阶 I–VI 识别参数）

- `hsv` 6 档（按 I→VI 排列）：I=`[0,0,48]–[179,70,215]`（灰）、II=`[0,0,100]–[179,70,255]`（白）、III=`[75,90,50]–[87,255,255]`（青）、IV=`[90,90,50]–[101,255,255]`（蓝）、V=`[21,95,22]–[29,255,255]`（黄）、VI=`[12,95,50]–[19,255,255]`（橙）。
- `inset=[0.14,0.2]`、`glyph_height=[0.28,0.68]`、`stroke_rows=[0.2,0.8]`、`foreground_fraction=[0.02,0.48]`、`max_center_offset=0.105`、`max_stroke_width=0.2`、`max_stroke_drift=0.08`、`min_convergence=0.04`、`min_color_fraction=0.85`、`min_contrast=16`、`max_background_value=105`。
- 字形表硬编码：`StrongholdTierGlyphs { "I","II","III","IV","V","VI" }`（`StrongholdTierBadgeConfig.h:10`）。
- 判别算法：`I` 靠上下截面各一段竖笔 + 漂移约束；`V` 靠两条斜笔在下截面合拢（`min_convergence`）（`tier:26-62`）；彩色字命中多个色域时"弃权返回 0"（`tier:116-118`）。

### 10.6 `strategy_grid.json`（策略页布局常量）

`scrollbar.columns=[956,1220]`、`track_y=[111,689]`、`scan_padding=[7,6]`、`thumb_width=[5,10]`、`min_height=48`、`min_value=100`、`max_saturation=32`、`min_fill=0.7`；`frame.viewport=[-566,93,546,615]`、`column_step=140`、`center_from_bottom_left=[64,-65]`、`inner_columns=[6,117]`、`right_edge=124`、`height=[108,136]`、`min_partial_height=30`、`candidate_left=-550`、`candidate_y=[150,650]`；`columns=[453,593,722,733,862,873,1002,1142]`、`portrait_max_saturation=109`、`portrait_min_value=96`。

### 10.7 场景/文案词表（`resource/tasks/StrongholdProtocol/StrongholdProtocol.json`）

| 任务 | 词表 | 用途 |
|---|---|---|
| `SettlementResultOcr` | `cleared` / `interrupted`（← 模拟完成 / 模拟中断） | 胜负 |
| `ShopBottomOcr` | `upgrade` / `confirm` / `maxed`（← 升级 / 确认升级 / (已)满级） | 升本状态机 |
| `ShopCardsOcr` | `0` / `empty`(←NO INFO) / `pact`(←含汉字) | 商店卡解析 |
| `ConfirmReadyOcr` | 确认准备 / 资金将在 / 临时整备区 | 弹窗 |
| `BountyTitle` | 悬赏决策（+ 繁简纠错 賞→赏、決→决） | 悬赏页 |
| `BountyMiddleCard` / `BountyConfirmBtn` | 悬赏 / 确认选择 | 悬赏三选一（固定选中间卡） |
| `StrategyTitle` | 选择策略 | 策略页判据 |
| `ReadyButton` / `ReadyClick` | 准备就绪 | 回合推进 |
| `StrategyPassed` | ①–⑨→数字, `^.*通过`→`#`, 余下非 `#0-9` 删除 | 通过次数 |
| `DragLevelOcr` / `DragInitialLevels` / `DragEliteLevels` | 按 I–VI 排列的 LV 文本表 | 普通/精锐判定 |

### 10.8 悬赏页是"固定选中间"

```cpp
// cpp:139-141
case Scene::BountySelect:
    ProcessTask(*this, { "StrongholdProtocol@BountyTitle" }).set_retry_times(1).run();
    break;
```
配合 `BountyMiddleCard` 的 `action: ClickSelf` + `next: [BountyConfirmBtn]`（json），链路是"点中间那张卡 → 点确认选择"，**没有三选一的评估**。这又是一处"无评估函数"的直接证据。

---

## 对『我们自己写脚本打卫戍协议』的启示（只描述机制，不写代码）

1. **思路次序可以被完全规则化**：MAA 没有评估函数也能稳定刷标，靠的是"场景识别优先级 + 严格前置条件 + 不确定就停"。先把"我现在在哪个界面"做扎实，收益远大于优化决策。
2. **"未知 ≠ 默认值"是最重要的工程原则**。金币、回合、名额、通过次数全部区分 `nullopt` 与 `0`，读不出就放弃该动作而不是猜。建议直接继承这一约定。
3. **名额计数是免费的"操作结果验证器"**。部署前后对比剩余可放置数，即可在不理解战斗的情况下判定"补位 / 换人 / 失败"，比截图像素比对可靠得多。
4. **清单驱动的强度榜 > 泛化评分**。`priority` 只有 7 条 + 8 个替补 + 1 个黑名单，却覆盖了绝大多数决策；自选编队、购买、出售豁免都复用同一张表。自研脚本可以先用"人工白名单 + 等阶分组"起步，而不是先写评分函数。
5. **经济策略是"清零 + 科技优先"**：钱不跨回合 ⇒ 每回合必须花完；升级优先于买人，仅当 `gold >= upgrade_cost` 时升本。若目标是刷次数而非高分，这条贪心规则几乎无需调整。
6. **刷新只在满级后开**，且用"货架签名连续两次不变"作为熔断，避免空转烧钱。若要加刷新，建议同时加这个无效检测。
7. **格子表 + 角色粗细分类就够用了**：8 个格位、一个 6 分支的职业权重（坦克3/近战2/先锋1/远程0/医疗-1），配合"近战先 path、远程先 safe、rear 兜底"三段式，就能覆盖全部部署决策。面向固定一个方向即可。
8. **只有"被挤下场"才卖人**，且卖人条件近乎苛刻（低阶、非精锐、不在白名单、场上席下无同名）。这是防止 AI 自我破坏的关键护栏，值得照抄。
9. **状态机需要"幂等回合"保护**：`round == round_done` 时只补点确认、不重复消费。自研流程应把"这一回合我已处理完"做成显式状态，而不是依赖 UI 变化。
10. **必须预留"布局未确认"熔断位**：一旦界面截图与预期不符就整轮放弃。MAA 用 `m_bench_shop_unconfirmed` 把一次误点升级为一次可控失败，这比"尽力继续"安全得多。
