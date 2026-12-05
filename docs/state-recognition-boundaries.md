# 状态识别：模块边界与游戏状态定义

本文为 state-recognition 定义模块职责、OCR 与游戏状态解析的分界，以及每种游戏状态的含义。本文不修改识别代码，也不改变 #1–#4 的验收条件。现状描述以 `handoff/state-recognition-v7` 分支上的 v7 分类解耦实现（`maa-structure-core-special-v7`）为准。本文提交时，这部分实现仍是该分支工作区中未提交的改动。

## 结论

- 识别链路分五层：存档读取、视觉观测、画面分类、字段解析、状态记录。前四层逐层只读上一层的输出。跨帧的当前状态推断不在本链路内。
- OCR 属于视觉观测层。它只回答「这个矩形里写的是什么字，模型的置信度是多少」，不知道画面类别，也不判断数值是否可信。
- 游戏状态解析由画面分类和字段解析两层完成。两层只读取观测结果，不读取像素，也不调用模型。
- 现有代码把四层写在同一个函数 `analyze_capture_archive` 里，约 170 行 if 链。类别、阶段和状态都用字符串表达，可以组合出规格不允许的状态。
- 下文定义三个互相独立的维度：画面类别、局内阶段、字段有效性。阶段和字段只在普通局内画面上有意义。

## 层次与职责

| 层 | 输入 | 输出 | 不负责 | 现有位置 |
| --- | --- | --- | --- | --- |
| 1. 存档读取 | 兼容存档目录 | `LoadedCapture`：RGB 帧、frame_id、原始 metadata | 判断画面内容 | `src/recognition.cpp` 的 `load_capture_archive` |
| 2. 视觉观测 | 帧、固定区域 | 文字读数（文字和置信度）、像素结构计数、几何校正后的子图 | 游戏语义、阈值取舍 | `src/neural_text.cpp`，以及 `src/analysis.cpp` 中的 `visible_combat_structure`、`transition_flare`、`timer_face`、资金图标和字形范围计数 |
| 3. 画面分类 | 观测集合 | 画面类别、特殊视角、原因、证据 | 读取字段值 | `analyze_capture_archive` 的 if 链 |
| 4. 字段解析 | 画面类别、观测集合 | 阶段、剩余时间、资金，各带有效性、原因和来源 | 改变画面类别 | 同一函数中的各个 rest 和 combat 分支 |
| 5. 状态记录 | 分析结果 | 不可变的历史 `StateRecord` | 判断记录是否代表当前状态 | `src/state.cpp` |

跨帧融合不在这五层之内。它把多帧的历史记录合成策略使用的当前状态，例如按时间淘汰旧值。这属于后续的缓存更新设计，本链路只产出单帧的历史观测。

### 依赖规则

- 第 3 层和第 4 层是纯函数。它们不持有模型、不读文件、不访问像素，用合成的观测集合就能测试，不需要 MAA 安装或真实截图。
- 第 4 层不能反过来影响第 3 层。字段解析失败不会改变画面类别，这对应 #2 和 #3 的「字段独立」要求。
- 第 3 层不能用字段解析的成功作为分类条件。v7 已经把盟约名称和敌人进度从普通战斗的分类门控中移除，这条规则把它固定为结构约束。
- 外部数据在边界处解析：第 1 层解析存档 JSON 和 PNG，第 5 层解析状态记录 JSON。第 2 到 4 层信任已解析的类型，不重复校验。

## OCR 与游戏状态解析的区别

| | OCR（第 2 层） | 游戏状态解析（第 3、4 层） |
| --- | --- | --- |
| 回答的问题 | 这块像素上写着什么字 | 这些字和像素特征在当前画面里代表什么游戏量 |
| 输入 | 像素和矩形 | 文字读数和结构计数 |
| 输出 | `text`、`confidence` | 类别、阶段、数值，以及 recognized 或 unknown |
| 失败的含义 | 读不出字，或读出的字置信度低 | 证据不足以确认某个游戏事实 |
| 知道布局吗 | 不知道。坐标由调用方给出 | 知道哪些区域对应哪些控件和字段 |
| 置信度 | 模型输出，未经校准，不是正确率 | 不产生概率，只做接受或拒识 |

置信度阈值（0.8、0.9、0.95）是第 3、4 层的取舍规则，不属于 OCR。现有代码里阈值和读取写在同一行，第 2 层因此看起来像在做判断。

几何校正和像素计数也属于第 2 层，例如 `timer_face` 把电视面板校正成 100×54 的子图，资金图标统计黄色像素。它们和 OCR 一样只描述画面，「黄色像素数不少于 200 才接受资金」这条规则属于第 4 层。

开发过程中已经见过的反例：S026 直接矩形裁剪把 38 读成 30，置信度 0.9804。S620 和 S656 的计时分别读成 33 和 56，人工真值为 32 和 39。这些都是第 2 层输出的高置信错字。提高置信度阈值消除不了这类错误，第 4 层只能靠格式、范围和布局校验去拒识。这是 #3 的核心问题。

## 游戏状态定义

游戏状态由三个独立维度描述。每个值都附带来源帧，并且一律为历史观测。

### 维度一：画面类别

每帧恰好属于一个类别。

| 类别 | 定义 | 当前支持范围 |
| --- | --- | --- |
| `out_of_game` | 不在任何一局中：卫戍协议入口、主菜单、难度选择 | 三组固定文字锚点 |
| `ordinary_in_game` | 局内且画面未被遮挡的常规视角。第 4 层只在这个类别上读取阶段和字段 | 休整：回合、休息一下、准备就绪和商店控件文字。战斗：回合、ESC、查看文字，加上四项像素结构证据 |
| `special_in_game` | 局内，当前界面遮挡或替换了常规视角，已确认是哪一种特殊视角，并且这个视角含有决策需要、其他画面得不到的信息。不读取普通字段 | 已实现：`result`（作战结束结果层）。已决定、未实现：`covenant_overlay`（盟约详情浮层）、`role_skill_overlay`（角色技能浮层） |
| `unknown` | 证据不足、画面不受支持，或画面不需要分析。附带一个原因 | 分辨率不符、加载与重连、过渡动画、完整信息页、选中干员、保护目标说明、未支持的结果层、证据不足 |

不设 `loading` 类别。加载、等待和重连画面一律返回 `unknown` 并拒识（2026-12-04 用户决定）。评估时拒识计为契约匹配，不计为识别正确。

登记特殊视角的判定规则（由 2026-12-04 用户决定归纳）：视角里有决策需要、而且在其他画面或本地记录里得不到的信息，才登记为特殊视角。只是重复已知信息的界面返回 `unknown`。

以下边界需要明确：

- 过渡和开场动画不是独立类别。它们是不稳定画面，返回 `unknown`，原因为 `unsupported_combat_transition_animation`。
- 盟约详情浮层登记为 `special_in_game/covenant_overlay`（2026-12-04 用户决定）。样本为 I120（叠在休整画面上）和 S220（叠在战斗画面上）。它显示的盟约叠加层数对决策重要，计算规则复杂，程序自行模拟不一定准确，所以要从画面读取。层数属于这个视角自己的字段，不是普通局内字段，定义见下文「盟约层数」。I120 目前被误判为 `ordinary_in_game`。S220 被 `层数` 锚点拒识为 `unsupported_covenant_tooltip`。两者都需要改为正向识别。这一决定取代了 2026-11-15 素材记录中「说明浮层统一 unknown」对盟约浮层的规定。
- 哪些干员激活了某个盟约，由本地的部署记录维护，不从这个浮层读取。这属于跨帧状态缓存，不属于单帧识别。
- 完整信息页（I090 顶部、I105 底部，以及中段滚动位置）不登记为特殊视角，返回 `unknown`（2026-12-04 用户决定）。它的内容在进入对局时已经能完整看到，局内再看没有意义。现有实现把顶部和中段识别为 `special_in_game/information`，按新契约需要改为拒识。I105 现在的拒识输出符合新契约。
- 角色技能浮层登记为 `special_in_game/role_skill_overlay`（2026-12-04 用户决定）。样本为 S320，显示的是开局所选角色的技能，这张样本里是「天空盒」。有些角色技能附带随局内状态变化的实时信息，例如按已购买的某类干员数量减免技能发动费用。这类数值的处理方式与盟约层数相同：从画面读取，作为这个视角自己的字段。现有代码把它拒识为 `unsupported_resource_tooltip`。这个原因名也需要改，因为它不是资源说明。每个技能有哪些实时字段，从静态知识库的角色技能记录推导，不在本文逐个列举。截至 2026-12-04，静态知识库的 SQLite 快照（`codex/static-knowledge-sqlite` 工作区 `build/` 下的 `knowledge.sqlite3`）只有盟约、干员、特质和资源表，没有角色技能表。上游原始数据 `activity_table.json` 的 `autoChessData.bandDataDict` 有 61 个角色条目，例如 `band_price` 对应天空盒，但只含名称和图标，技能效果文本不在已抓取的文件里。补齐角色技能数据属于静态知识库的后续工作。
- 选中干员返回 `unknown`，原因 `unsupported_selected_operator`（2026-12-04 用户认可）。它显示干员的技能、天赋、装备和所属盟约，点界面外即可退出，这些内容来自静态知识库或本地记录。样本为 S345、I122。拖动部署干员时，这个浮层可能短暂出现。识别侧返回 `unknown` 即可。未来的点击和策略层在部署后校验状态时，要把它当作短暂的中间画面重新截图等待，不能当作部署失败或触发急停的依据。
- 保护目标说明（S340）返回 `unknown`，原因 `unsupported_goal_tooltip`（2026-12-04 用户决定）。它只在鼠标按住蓝色保护目标点时出现，松开即消失，正常操作中基本不会触发。

样本 ID 来自 `.scratch/state-recognition/samples/` 下两批素材的 manifest。S 开头的属于 `state-recognition-20261115-095728` 开发组，I 开头的属于 `ticket02-isolated-20261116-103352` 独立验证组。

- `unknown` 的原因是第 3 层的输出，不是额外的类别。现有原因字符串分散在代码里，建议统一成枚举。

### 维度二：局内阶段

只在 `ordinary_in_game` 上有值。其他类别的阶段一律为 unknown，原因为 `screen_not_supported`。

| 阶段 | 定义 | 当前证据 |
| --- | --- | --- |
| `rest` | 两次作战之间的休整，可以购买和部署 | 「休息一下」文字 |
| `combat` | 本方作战进行中，敌人尚未全部出完或击破 | 敌人进度 `a/b` 且 a < b |
| `waiting` | 本方作战已结束，等待队友完成 | 底部「作战结束,等待队友完成作战」文字 |
| unknown | 不能确认属于以上哪个阶段 | 进度不可读，或进度已满但没有等待文字 |

阶段是游戏流程的位置，画面类别是这一帧能否读取的结论，两者不能互相推出。`ordinary_in_game` 不推出 `combat`，读到计时也不推出战斗仍在进行。现有代码遵守这一点。

### 维度三：字段与有效性

| 字段 | 适用阶段 | 含义 | 不适用时 |
| --- | --- | --- | --- |
| `remaining_time` | `combat`、`waiting` | 电视面板显示的剩余秒数 | 休整阶段为 unknown，原因为 `no_supported_visible_timer`，不填 0 |
| `funds` | `rest` | 商店展开时黄色图标旁的资金。白色 C 是部署费用，不是资金 | 商店折叠时为 unknown，原因为 `shop_collapsed` |
| `covenant_layers` | 所有阶段 | 顶部 HUD 每个盟约图标下方的层数（2026-12-04 用户确认是层数），按盟约分别记录。值的定义见下文「盟约层数」 | 尚未实现。图标被遮挡或数字读不出时，该盟约的层数为 unknown |

每个字段的状态是 `recognized` 或 `unknown`。`recognized` 必须有值，`unknown` 必须没有值并附带原因。规格中提到的「待核验」状态目前没有实现，需要时再加。

所有字段和类别都是历史观测，`StateRecord.observation_status` 固定为 `historical`。读回的历史记录不能自动成为当前值。

### 盟约层数

层数的定义由用户在 2026-12-04 给出：

- 读取范围是本局所有可用的盟约。每个盟约是完全可用、部分可用还是不可用，在开局时就能确定。这份清单是本局的前提信息，不从层数画面读取。
- 层数取自然数，分为两种：
  - 永久层数在本局内一直有效，可以认为只会单调增加。
  - 临时层数在战斗回合结束后消失，部分干员的盟约技能等效果可以把它转化为永久层数。画面上临时层数用橘黄色字体显示。
- 层数读不出来时，该盟约的层数为 unknown，不能填 0，也不能沿用旧值。

层数有两个来源：

- 普通局内画面的顶部 HUD：每个盟约图标下方有层数。这是主要来源，不需要打开浮层。S220 中精准和叙拉古的图标下都显示 2，与浮层的 `层数 2` 一致。HUD 的规则由用户在 2026-12-04 说明：
  - 只显示本局可用的盟约，不显示其他盟约。
  - 已激活和层数更多的盟约排在前面。
  - 未激活的盟约图标显示为灰色，但未激活的盟约也可能有层数。所以灰色只表示未激活，不表示层数为 0。
  - 可用盟约过多时，HUD 可以横向划动，单帧只能看到其中一部分。划不到的盟约在这一帧里是「未观测」，不是「没有层数」。当前阶段不发送游戏输入，不能主动划动 HUD。
- 盟约的身份靠图标下方的名称文字识别，名称再对照静态知识库的盟约候选。知识库查不到的名称记为未匹配，与「画面类别未知」是不同的状态。
- `covenant_overlay` 浮层：一次只显示一个盟约的详情，右侧有翻页箭头，右上角显示 `层数 N`。HUD 读不到的盟约，或者需要核对时用它。浮层里的激活进度（`1/2 尚未激活`）和成员干员列表由本地记录维护，不需要读取。

以上关于画面布局的描述来自 S220 一张开发样本。临时层数（橘黄色）在 HUD 和浮层上的显示方式还没有样本，等用户补充后再定读取规则。在此之前，实现只读不带临时层数的画面，遇到橘黄色数字时整项返回 unknown，避免把临时层数当成永久层数。

「永久层数单调不减」可以作为跨帧缓存的一致性检查：某帧读到的永久层数比已知值小，应判定为误读或需要复核，不覆盖旧值。这个检查放在跨帧缓存里，单帧识别不知道旧值。

### 遮挡与可交互性

画面类别回答的是一个读取问题：这一帧能否安全地读取普通局内字段。某个操作当前能否执行是另一个问题，属于未来的策略和输入层，不属于本链路。I120 这类局部浮层把这两个问题分开了。按用户描述，它不影响商店和开始对局，但挡住了干员部署。

处理规则：

- 浮层视角（`covenant_overlay`、`role_skill_overlay`）只读取自己的字段，不发布普通局内字段。浮层下仍然可读的资金也会是 unknown，这是保守取舍。
- 以后如果需要在浮层下读取字段，再为具体视角单独声明它不遮挡的字段，并用样本验证。不预先做通用的逐区域遮挡判断。
- 「部署是否可用」这类可交互状态留给点击工具和策略层设计，不放进画面类别。点击工具已经在点击前校验状态，可以在那里扩展。

## 现有代码与目标边界的差距

以下是本文发现的结构问题，不在这次修复范围内。

1. 四层写在同一个函数里。约 30 个固定区域坐标以字面量写在调用处，分类分支和字段分支共用局部变量。例如 `rest` 文字既是分类锚点，又是阶段证据。
2. 类型允许非法状态。`category`、`status`、`stage.value` 都是 `std::string`。可以写出带 `special_view` 的 `ordinary_in_game`、没有值的 `recognized`，或者拼错的类别名，编译器都不会拒绝。
3. 第 3、4 层无法脱离模型测试。现有测试都要经过 `analyze_capture_archive`，因而依赖 MAA 安装和真实或合成的 PNG。分类规则的单元测试必须先跑 OCR。
4. 文件名与职责不符。`recognition.cpp` 和 `recognition.hpp` 只做存档读取。OCR 类 `NeuralTextRecognizer` 声明在 `analysis.hpp` 里。
5. `NeuralTextRecognizer` 在每次分析时构造，最多两次（通用模型和字符模型），每次都加载 ONNX 会话。离线批量评估可以接受，实时链路会有问题，届时需要测量。

## 目标接口草图

以下只是类型草图，未实现，名称可以再调整。

```cpp
// 第 2 层：只描述画面
struct TextReading { std::string text; double confidence; };      // 模型输出，未校准
enum class Anchor { RoundLabel, RestPhase, Ready, Escape, View, EnemyProgress, /* ... */ };
struct ScreenObservations {
    std::map<Anchor, TextReading> text;
    CombatStructureCounts combat_structure;   // return_red, counter_white, view_ring, visible_regions
    bool transition_flare;
    FundsLayoutCounts funds_layout;           // yellow_icon_pixels, outside_glyph
    std::optional<TextReading> funds_digits, tv_timer;
};
ScreenObservations observe(const Frame&, OcrModels&);              // 唯一接触像素和模型的入口

// 第 3 层：纯函数
enum class ScreenCategory { Unknown, OutOfGame, OrdinaryInGame, SpecialInGame };
enum class SpecialView { Result, CovenantOverlay, RoleSkillOverlay };
enum class RejectReason { UnsupportedDimensions, TransitionAnimation, ReconnectOverlay, /* ... */ };
using Classification = std::variant<
    struct OutOfGame   { std::string anchor_set; },
    struct Ordinary    { OrdinaryLayout layout; },     // Rest 或 Combat 布局
    struct Special     { SpecialView view; },
    struct Rejected    { RejectReason reason; }>;
Classification classify(const ScreenObservations&);

// 第 4 层：纯函数，只在 Ordinary 上调用
template <class T> using Field = std::variant<Recognized<T>, Unknown>;   // Recognized 必有值
struct CovenantLayers { Field<Layers> permanent; Field<Layers> temporary; };   // Layers：自然数
struct CoreFields {
    Field<Stage> stage; Field<Seconds> remaining_time; Field<Funds> funds;
    std::map<CovenantId, CovenantLayers> covenant_layers;   // 来自顶部 HUD
};
CoreFields parse_fields(const Ordinary&, const ScreenObservations&);
```

用 `variant` 表达类别后，`special_view` 只能出现在 `Special` 上，非普通画面不可能带有字段值。`Seconds` 和 `Funds` 是不同的类型，资金不能误传给计时字段。

`observe` 应一次性读取全部锚点。现有最长路径（战斗分支）已经读取 29 个通用文字区域，加一次计时读取，比全部锚点只少几个（据代码计数推断，未计时）。一次读全的额外 OCR 开销很小，换来的是第 3、4 层成为不依赖读取顺序的纯函数。实现前应先测量单帧耗时，确认这个判断。

## 与 issue 的对应

| Issue | 涉及层 | 说明 |
| --- | --- | --- |
| #2 画面分类 | 第 3 层，以及第 2 层的结构计数 | I120 应识别为 `covenant_overlay`，目前误判为普通局内。完整信息页改为拒识后，I105 的现有输出符合契约，I090 等原先识别为 `information` 的样本需要改为拒识 |
| #3 计时误读 | 第 2 层的 `timer_face` 与 OCR，第 4 层的计时接受规则 | 高置信错字来自第 2 层。修复应在第 2 层改进读取，或在第 4 层增加可证明的校验，不能借第 3 层拒识来掩盖 |
| #4 跨局资金 | 第 2 层的资金布局计数，第 4 层的资金接受规则 | 布局守卫属于第 4 层规则，它所用的计数来自第 2 层 |
| #1 总验收 | 全部五层 | 第 5 层已在有限范围内完成 |

## 建议的迁移顺序

每一步都不改变行为，可以单独验证：用 `scripts/recognition-regression.ps1 -Compare` 对比基准，924 个存档的输出必须全部逐字节一致。基准在仓库外，于 v7 提交 `ebee909` 上记录，覆盖三个数据集的全部存档，包括未标注帧和留出验证组。纳入留出组没有泄漏，因为比较只看输出是否变化，不涉及标签。修 #2、#3、#4 时输出会有预期内的变化，届时应改用 `evaluate-recognition.ps1` 评估，并且不能根据留出组的逐图差异调参。

1. 把文件名与职责对齐：存档读取和 OCR 各自放进独立的头文件和源文件。
2. 抽出 `observe`，产出 `ScreenObservations`，原函数改为基于它做判断。
3. 抽出 `classify` 和 `parse_fields`，引入枚举和 `variant` 类型。JSON 输出保持现有字符串，避免改动状态记录格式。
4. 为 `classify` 和 `parse_fields` 补上直接构造观测的单元测试，覆盖每个类别、每个拒识原因和每个字段的 unknown 路径。

在这之后再修 #2、#3、#4，修复都会落在单一层内。

## 待确认事项

- 临时层数（橘黄色）的样本，由用户之后补充。
- 角色技能的效果数据需要补进静态知识库，之后才能确定哪些技能带有实时字段。
- HUD 被划动后的样本，用来确认划动状态下的布局。
- 是否需要「待核验」这个字段状态。
