# StrongholdAssistant v1.3.14 全局信息与单局信息的识别、收集与管理：实现精读

> 调研日期：2026-12-06。研究对象：[LBEILC/StrongholdAssistant](https://github.com/LBEILC/StrongholdAssistant)（README 名称「高效雅雅·卫戍协议助手」），`main` 分支 HEAD `12a980e6c8ca4c1f362846487bb092f25f5c95b0`（提交信息 `Release v1.3.14`，2026-12-03 11:36:44 +0800）。
> 本文档是**实现精读**，只回答"它如何获得、整理和保存信息"，并简述决策层如何读取这些信息。姊妹篇：[research-maa-stronghold-protocol-v6.23.0.md](research-maa-stronghold-protocol-v6.23.0.md)（MAA 自动对局）、[research-stronghold-protocol-strategy-reference.md](research-stronghold-protocol-strategy-reference.md)（策略参考）。
>
> 获取方式：`git clone --depth 1` 到本机临时目录，只读阅读，未构建、未运行其中任何脚本。仓库元数据、issue 与提交计数来自 `gh api`（2026-12-06 查询）。源码镜像不入库。
>
> 文中链接均固定到上述 SHA。下文用 `B` 指代 `https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0`；Core 指 `src/ASPAssistant.Core`，Host 指 `src/StrongholdAssistant.Host`。

来源分级（标在结论后）：

- **[S]** 该 SHA 下的一手源码、数据文件或 JSON Schema，附文件与行号。
- **[D]** 该 SHA 下的仓库一手文档（`README.md`、`ASSETS.md`、`NOTICE`）。这些是作者陈述，未经本次运行验证。
- **[I]** GitHub issue 与作者回复（一手，属陈述，非代码）。
- **[推测]** 本文作者基于代码的推断，未被代码或文档直接说明。
- 第 11 节"对本项目的启示"全部是**建议**，不是事实。

术语沿用 [GLOSSARY.md](../GLOSSARY.md)：「卫戍协议静态知识库」「知识快照」「局面观测」「已确认状态」「干员盟约成员关系」。

---

## 结论摘要

1. **定位不同于 MAA**：它是贴在游戏窗口旁的**观测侧栏**。默认只截图不操作，读取「我的干员」、本地控制接口和覆盖层等功能需要用户开启 [D]（README:170）。全部单局信息来自截图，不读内存，不注入游戏 [D]（README:170）。代码是 C#/.NET 8 + WPF + WebView2，识别底层是 MaaFramework（PaddleOCR ONNX）和 OpenCvSharp [S][D]。
2. **单局状态的核心约定是"每个字段自带来源标签"**：`MatchFact<T>(Source, Value)`，来源取 `read`/`inferred`/`confirmed`/`unknown`，"未知"用 `null` 表示，空数组表示"明确观察到没有" [S]（[MatchState.cs:3-9](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/MatchState.cs#L3-L9)）。导出局面时会丢弃回合号与当前回合不一致的读数（[HostApi.MatchState.cs:63-66](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchState.cs#L63-L66)）[S]。
3. **识别主循环是一个单线程、按画面优先级短路的扫描器**：间隔 800/250 ms（休整期 ≤400 ms，战斗 1200 ms，无画面 2000 ms，敌人面板 150 ms），用信号量防重入。按"机变页 → 敌人面板 → 模式菜单 → 战斗回合 → 开局信息页 → 遮挡/确认弹窗 → 商店 → 主题 → 经济 → 场上 → 盟约栏/策略"的顺序判定 [S]（[OcrScannerService.cs:372-607](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L372-L607)）。
4. **坐标体系是"1920×1080 基准 × 短边比例 s × 实测 UI 缩放 k"**。k 不读设置，而是**从像素实测**：商店用卡距（218–246 px 搜索），信息页用标题条左边缘，顶栏盟约用外圈弧线，结果限制在 [1, 100/90] 区间 [S]（[GameUiScale.cs:17-88](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/GameUiScale.cs#L17-L88)、[CovenantBarReader.cs:38-67](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CovenantBarReader.cs#L38-L67)）。
5. **OCR 只用于文字，且每个读数都有结构性校验**：回合限定 1–20、数字正则 `^\d{1,3}$`、名称只按完整目录名匹配（长名优先）、手写的字形纠错表。**OCR 置信度被丢弃**：`ParseOcrDetail` 只取 `text` 和 `box` [S]（[MaaOcrEngine.cs:321-352](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L321-L352)）。
6. **防抖与确认全部使用"连续 N 帧"规则**：商店卡消失要连续 2 次扫描漏检才移除；主题切换要连续 3 帧；开局页消失要连续 3 次；回合跳 +2/+3 要 2 帧，更大跳变要 5 帧且超过 3 s；起始资金要同值连续 2 帧 [S]（见第 5、7 节）。
7. **场上认人是该仓库最复杂的状态机**：每帧先读格子的"阶数角标"占用，再推断移动、卖出和三合一事件，最后做身份识别。身份识别融合冻结的 Spine 小人模板（`CCoeffNormed` + 色差）、本局学到的个人模板和 MobileNetV3-Small ONNX 模型（权重 0.1）。分差超过阈值标为 `auto`，否则为 `pending` 并给出前 3 名候选，让用户点选 [S][D]（第 6 节）。
8. **全局信息全部是离线生成的静态 JSON**：来源是 Kengxxiao/ArknightsGameData，**固定到提交** `9a71210…`，按 `activity_table.AUTOCHESS` 选当前赛季；赛季标识 `act3autochess/V3_1_1` 写进 `strategies.json`，也作为决策模型的版本门槛 [S]（第 3 节）。联网的全局信息只有一张"回合基础资金表"，下载时用目录指纹（FNV-1a 16 位）校验版本 [S]。
9. **持久化分三层**：用户数据（`%AppData%\StrongholdAssistant`，原子写并保留 `.bak`）、限额失败诊断（PNG+JSON，保留 10/30 组）、可选的"采集包"（整局帧 JPEG、`rounds.jsonl`、`log.jsonl.gz`、`result.json`，只保留最近 3 局）[S]（第 8 节）。

---

## 1. 项目画像与证据范围

| 项 | 内容 | 来源 |
| --- | --- | --- |
| 语言/框架 | C#（.NET 8 SDK）、WPF + WebView2 宿主、Svelte 5 前端 | [D] README:189-204 |
| 识别依赖 | MaaFramework（OCR、WGC 截图、FeatureMatch）、OpenCvSharp（模板匹配、DNN）、ONNX Runtime（商店决策模型） | [S] [MaaOcrEngine.cs:78-89](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L78-L89)、[SpriteModelMatcher.cs:28-34](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L28-L34)、[ShopPolicy.cs:1-4](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/ShopPolicy.cs#L1-L4) |
| 上游 | 识别与数据底子来自 bingyunhe/asp-assistant-arknights（其上游是 Moonfair/ASP_Assistant） | [D] README:215、[NOTICE:4-10](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/NOTICE#L4-L10) |
| 历史 | 仓库创建于 2026-11-11，共 67 个提交（`gh api` 分页 `rel="last"` page=67），21 个 issue/PR | [S]（gh API 元数据） |
| 支持画面 | 3:2 到 16:9；游戏内「界面缩放」90–100 自动识别 | [D] README:161；[S] [WindowGeometry.cs:30-31](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/WindowGeometry.cs#L30-L31) |

主要证据文件（本文按需引用行号）：`Core/Services/OcrScannerService.cs`（扫描主循环）、`EconomyReader.cs`、`ShopReader.cs`、`FieldTracker*.cs`、`SpriteMatcher*.cs`、`SpriteModelMatcher.cs`、`Core/Models/MatchState.cs`、`data/schemas/match-state.schema.json`、`Host/HostApi.*.cs`、`Host/CollectionStore.cs`、`Host/CollectionRounds.cs`、`Host/DiagnosticsStore.cs`、`scripts/gamedata/*.py`。

浅克隆只有 HEAD 一个提交，本文**没有**做逐提交演化分析。

---

## 2. 截图层：画面从哪里来、如何保证可用

### 2.1 三条截图通道

| 通道 | 实现 | 关键约束 | 来源 |
| --- | --- | --- | --- |
| PC 首选：WGC | `MaaWin32Controller` + `Win32ScreencapMethod.FramePool`，**输入方法设为 `None`**；原始尺寸，不经 PNG 中转 | 截图尺寸必须等于客户区，否则回退 | [S] [PcWindowCapture.cs:21-27](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/PcWindowCapture.cs#L21-L27)、[:82-96](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/PcWindowCapture.cs#L82-L96) |
| PC 回退：BitBlt | `CopyFromScreen` 客户区 | 游戏必须在前台；截图前后客户区矩形和前台窗口都不能变；画面中心落在桌面窗口（`Progman`/`WorkerW`）时丢弃 | [S] [ScreenCaptureService.cs:62-140](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenCaptureService.cs#L62-L140) |
| 模拟器：ADB | `Connection.CaptureAdbScreen` | MuMu/雷电 | [S] [ScreenCaptureService.cs:35](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenCaptureService.cs#L35)；[D] README:157 |

**WGC 陈旧帧判定**：MaaFramework 绑定不提供帧时间戳，所以代码对每帧像素做 SHA-256，**连续 2 秒哈希不变就视为旧帧**，并回退到 BitBlt [S]（[PcWindowCapture.cs:98-106](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/PcWindowCapture.cs#L98-L106)）。WGC 连续异常退出后由 `CrashGuard` 禁用 WGC [S]（[:69](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/PcWindowCapture.cs#L69)）。

### 2.2 工作帧规格

- 宽度超过 `MaxCaptureWidth = 1920` 时双线性缩小。识别循环拿到缩小后的 `Bitmap` 直接计算指纹，避免"编码 PNG 再解码"[S]（[ScreenCaptureService.cs:25](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenCaptureService.cs#L25)、[:198-215](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenCaptureService.cs#L198-L215)）。
- 后台扫描传**未压缩 BMP**，只在保存现场时才转 PNG [S]（[:186-195](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenCaptureService.cs#L186-L195)、[OcrScannerService.cs:738-746](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L738-L746)）。
- 宽度低于 1600 的截图（如录屏）按整数倍（2–4）双三次放大后再识别，因为 1080p 下盟约名字只有约 12 px 高 [S]（[ScreenshotNormalizer.cs:9-54](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenshotNormalizer.cs#L9-L54)）。
- **局部截图探针**：敌人面板是悬停弹窗，只停留 1–2 s，而一轮扫描要 2–3 s。所以另起 300 ms 定时器，只截面板标题一小块；命中后再截整图暂存一张，留给下一轮读取 [S]（[OcrScannerService.cs:173-183](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L173-L183)、[:609-626](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L609-L626)、[ScreenCaptureService.cs:147-184](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScreenCaptureService.cs#L147-L184)）。

### 2.3 分辨率与 UI 缩放适配

公式在各读取器中一致：`s = min(W/1920, H/1080)`，再乘以实测 UI 缩放 `k`。各界面按自己的锚点换算：商店锚定右下，信息页锚定顶部并水平居中，顶栏锚定顶边中心 [S]。

| 测量对象 | 方法 | 来源 |
| --- | --- | --- |
| 商店 k | 在卡身高度带内累加每列的竖边强度，在 218–246 px（×s）范围内搜索使"相隔整数个卡距的竖边乘积和"最大的间距 p，`k = p / 220` | [S] [GameUiScale.cs:49-88](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/GameUiScale.cs#L49-L88) |
| 信息页 k | 找标题灰底条（R 50–80 且三通道近等），取左边缘的中位数，`k = (W/2 − left) / 852s` | [S] [GameUiScale.cs:17-47](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/GameUiScale.cs#L17-L47) |
| 顶栏盟约 k | 收店时卡距测不准，改用盟约外圈左上弧的蓝边命中数（满 30 点直接采纳，≥24 点取最佳） | [S] [CovenantBarReader.cs:38-67](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CovenantBarReader.cs#L38-L67) |
| 区域换算 | `InformationRegion`：横向以中心为原点乘 k，纵向乘 k 并按顶部锚定 | [S] [GameUiScale.cs:94-103](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/GameUiScale.cs#L94-L103) |

固定百分比 ROI 只保留在上游遗留的 `GarrisonOcrStrategy` 中（开局页标题带、盟约面板等）[S]（[GarrisonOcrStrategy.cs:6-26](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/GameModes/GarrisonProtocol/GarrisonOcrStrategy.cs#L6-L26)）。

**已知坑：DPI 元数据**。issue #8 报告：截图 PNG 带 144 DPI 时，`DrawImageUnscaled` 复制到 96 DPI 位图会留下未覆盖区域，场上识别结果为空。作者在 v1.2.7 把所有位图复制改成显式像素矩形，并加了"同像素、不同 DPI 结果逐字节相同"的回归测试 [I]（issue #8 作者回复）。

---

## 3. 全局信息：静态知识库与跨局用户数据

### 3.1 随包静态数据（卫戍协议静态知识库）

启动时必须存在的文件清单写在代码里，缺任何一个就拒绝启动 [S]（[HostApi.cs:62-66](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L62-L66)、[:75-76](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L75-L76)）：

`strategies.json`、`operators.json`、`equipment.json`、`equipment_categories.json`、`covenants.json`、`covenant_ids.json`、`covenant_effects.json`、`bosses.json`、`enemy_types.json`、`enemies.json`、`bounties.json`、`codex_extra.json`、`round_income.json`、`garrison_routes.json`、`equipment_effects.json`、`strategy_effects.json`、`garrison_maps.json`、`garrison_spawns.json`、`enemy_attack_parameters.json`、`enemy_buffs.json`、`summons.json`。

识别资源（不在必需清单中，按需加载）：

| 资源 | 用途 | 来源 |
| --- | --- | --- |
| `data/model/ocr/{det,rec}.onnx`、`keys.txt` | PaddleOCR（经 MaaFramework），CPU 推理，ORT 单线程 | [S] [MaaOcrEngine.cs:78-89](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L78-L89) |
| `data/field/tier-1..6.png` | 场上阶数角标模板 | [S] [FieldReader.cs:58](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldReader.cs#L58) |
| `data/sprite-templates.bin.gz` | 场上小人模板包（自定义二进制 `SPRT0001–0004`，含皮肤、阶数、原点、BGR + 掩码） | [S] [SpriteMatcher.cs:39-75](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteMatcher.cs#L39-L75)；[D] ASSETS:59 |
| `data/sprite-model.onnx` + `sprite-model-classes.json` | MobileNetV3-Small 小人分类，217 类 | [D] ASSETS:89；[S] [SpriteModelMatcher.cs:19-52](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L19-L52) |
| `data/operator_avatars/**` | 禁用头像模板（默认、精二、皮肤） | [D] ASSETS:56-57 |
| `data/roster_templates.json` | 物资调配页的皮肤、技能、模组特征 | [D] ASSETS:64 |
| `data/covenant_bar_digits.json` | 顶栏盟约层数的数字字形位图 | [S] [CovenantBarReader.cs:16-18](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CovenantBarReader.cs#L16-L18) |
| `data/garrison_board_refs.json`、`garrison_maps.json` | 地图颜色指纹、镜头角点、可放置格 | [S] 文件头 `_notice` 字段 |

**生成与版本化**：

- `scripts/gamedata/source.py` 从 `Kengxxiao/ArknightsGameData` 下载**固定提交**的国服表（`activity_table`、`character_table`、`skill_table`、`range_table`、`uniequip_table`、`handbook_team_table`、`battle_equip_table`、`skin_table`、`enemy_handbook_table`、`char_patch_table`、`enemy_database`），以及当前赛季引用的全部关卡 JSON [S]（[source.py:11-14](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/scripts/gamedata/source.py#L11-L14)、[:110-126](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/scripts/gamedata/source.py#L110-L126)）。
- 当前赛季按 `activity["AUTOCHESS"]` 中编号最大的 `actNautochess` 加最大版本 `V*` 选取 [S]（[source.py:22-28](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/scripts/gamedata/source.py#L22-L28)）。固定提交记录在 [upstream.json](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/scripts/gamedata/upstream.json)（`commit: 9a71210…`、`previousCommit: 7e56005…`）[S]。
- 下载缓存按短 SHA 分目录；完整读取并解析 JSON 后才原子替换，失败时下次重新下载 [S]（[source.py:84-108](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/scripts/gamedata/source.py#L84-L108)）。
- 赛季标识 `season: "act3autochess/V3_1_1"` 写在 `strategies.json` 中 [S]（`data/strategies.json:5`）。宿主把它转成 `gameDataVersion`（`/` 换成 `@`）[S]（[HostApi.cs:144](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L144)）。决策模型据此做版本门槛：只接受完全相等，或 `V3_1_1` 对 `V3_1` 的显式兼容 [S]（[HostApi.Strategy.cs:12-13](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Strategy.cs#L12-L13)、[ShopPolicy.cs:83](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/ShopPolicy.cs#L83)）。
- 手工维护的数据与抓取数据分文件存放，重生成不会覆盖手工分类（如 `equipment_categories.json`）[S]（[JsonDataStore.cs:59-80](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Data/JsonDataStore.cs#L59-L80)）。
- 启动时把多份 JSON 合并成一个内存 `Catalog`，供界面和识别共用。干员携带 `core`/`extra` 盟约 ID（即"干员盟约成员关系"），收入来源用正则从装备和干员特性文本中提取（`(之后每回合开始时|下回合)额外获得(\d+)资金`）[S]（[HostApi.cs:79-143](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L79-L143)、[HostApi.Economy.cs:29-46](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L29-L46)）。

### 3.2 联网的全局信息

| 数据 | 方向 | 版本保护 | 来源 |
| --- | --- | --- | --- |
| 回合基础资金表 `income-table` | 下载 `https://sa.lubeiluchen.com/api/income-table`，缓存为 `income-table.json` | 表内 `Fingerprint` 必须等于本地目录指纹；行做范围校验（回合 1–30，金额 0–200）；同键取最小值 | [S] [HostApi.IncomeSharing.cs:88-120](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.IncomeSharing.cs#L88-L120) |
| 匿名资金样本上报 | 可选，每局结束时 POST `/api/income`，附带可重置的本机随机 ID | 同上指纹；只上报回合 1–15、非负、且无特殊经济规则策略的样本 | [S] [:52-86](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.IncomeSharing.cs#L52-L86) |
| 目录指纹 | 按目录顺序拼接盟约 ID、非自选干员名、装备名和策略 ID，做 UTF-8 FNV-1a，取低 16 位 | — | [S] [:24-38](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.IncomeSharing.cs#L24-L38) |
| 广场、云同步、森空岛战绩 | 用户可选 | — | [D] README:174 |

随包的 `round_income.json` 提供默认表和 `estimated` 回合集合，作为没有共享表时的兜底 [S]（[HostApi.cs:150-152](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L150-L152)）。

### 3.3 跨局用户数据

全部存放在 `%AppData%\StrongholdAssistant`（多开时为 profile 子目录）[S][D]（[AssistantProfile.cs:12](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/AssistantProfile.cs#L12)、README:49）：

| 文件 | 内容 | 来源 |
| --- | --- | --- |
| `settings.json`、`session.json`、`lineups/` | 设置、目标阵容与追踪、阵容库 | [S] [HostApi.cs:45-47](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L45-L47)、[:154-155](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.cs#L154-L155) |
| `roster.json` | 「我的干员」：皮肤、技能、模组、潜能、自选编队（在物资调配页自动横向滑动并识别） | [S] [HostApi.Roster.cs:31-44](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Roster.cs#L31-L44)；[D] README:119 |
| `history.json`、`history-deleted-skland.json` | 对局记录 | [S] [HostApi.History.cs:19-49](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.History.cs#L19-L49) |
| `base-money.json` | 本机学到的每回合起始资金，键为 `模式|单人|回合`，取最小值 | [S] [HostApi.IncomeSharing.cs:58-67](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.IncomeSharing.cs#L58-L67) |
| `income-table.json`、`share-id.json` | 共享资金表缓存、匿名 ID | [S] 同上 |

**写入方式**：先写 `.tmp` 并 `Flush(true)`，再用 `File.Replace` 生成 `.bak`。读取时若 JSON 损坏，就把坏文件改名为 `.broken-时间戳`，再尝试 `.bak` 并回写。两者都不可用时从空开始，不抛错 [S]（[UserJsonFile.cs:8-52](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Data/UserJsonFile.cs#L8-L52)）。

---

## 4. 识别主循环：画面判定顺序与节奏

### 4.1 调度

- `System.Timers.Timer`，默认 800 ms；「快」档 250 ms；休整棋盘可见时取 `min(配置, 400)`；战斗中 1200 ms；截不到图或在模式菜单时 2000 ms；敌人面板打开时 150 ms 快扫 [S]（[OcrScannerService.cs:51-66](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L51-L66)、[:317-327](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L317-L327)、[:409](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L409)、[:446](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L446)、[:658](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L658)）。
- 用 `SemaphoreSlim(1,1)` 防重入；扫描期间停掉定时器，间隔从**本轮结束**起算 [S]（[:300-308](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L300-L308)、[:343-354](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L343-L354)）。
- 用户手动点「识别」时优先：定时轮在 `ManualWaiting` 时直接让出 [S]（[:185-208](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L185-L208)、[:298](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L298)）。

### 4.2 一帧内的判定顺序（`ScanFrameCoreAsync`）

[S]（[OcrScannerService.cs:372-607](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L372-L607)）：

1. **刷新等待窗**：截图开始时间早于"刷新键 + 500 ms"的帧直接丢弃，防止慢 OCR 返回后重新显示旧商店标记（[ShopRefreshWindow.cs:11-24](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopRefreshWindow.cs#L11-L24)）。
2. **机变（adapt）页**：先用标题颜色过滤，再交给 `AdaptReader`（[:380-389](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L380-L389)）。
3. **敌人面板**：像素判定面板可见后只读敌人，本帧跳过其他读取（[:391-392](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L391-L392)、[:638-660](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L638-L660)）。
4. **模式菜单**：4 个像素点颜色判定（青色开始按钮、金色标准模拟），命中则清空经济、商店和棋盘读数（[:396-412](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L396-L412)、[ScanHudPixels.cs:8-15](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScanHudPixels.cs#L8-L15)）。
5. **战斗回合**：取顶栏金色敌人图标面积和青底回合数字字形，得到 20×12 的 G 通道签名。若与上一帧签名相同（变化超过 45 的像素不多于 2 个），**直接沿用上一帧回合，跳过 OCR**（[:413-458](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L413-L458)、[ScanHudPixels.cs:19-52](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ScanHudPixels.cs#L19-L52)）。
6. **开局信息页**（见 5.6）（[:460-476](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L460-L476)）。
7. **遮挡/确认弹窗**：先用像素判断棋盘是否被遮挡或打开了详情；疑似时 OCR 中央区域找「确认准备」（[:478-497](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L478-L497)）。
8. **商店**：名称条指纹不变就复用上次结果，变化才 OCR；**先发布商店结果**，再做后续读取（[:499-541](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L499-L541)）。
9. **游戏主题**（终端 / 乌萨斯 / 可露希尔，影响全部 ROI）（[:545-555](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L545-L555)）。
10. **经济读数**（[:558-571](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L558-L571)）。
11. **场上观测**，交给宿主的 `FieldReader`/`FieldTracker`（[:574-587](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L574-L587)）。
12. **盟约栏、策略头像、自选编队**（`ObserveMatchFrameAsync`）（[:596-598](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L596-L598)）。

扫描中的异常统一捕获，并通过 `RecognitionFailed` 事件把截图、原因和 OCR 步骤交给诊断存储（[:336-342](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L336-L342)）[S]。

### 4.3 读数缓存（增量更新）

| 层 | 缓存键 | 失效条件 | 来源 |
| --- | --- | --- | --- |
| 商店名称条指纹 | 底部名称带缩到 768×24 灰度，再取横向梯度（抵消扫光） | 每 16 列一块，块内绝对差之和 >160 即视为变化；可按卡位局部判断 | [S] [ShopFrameFingerprint.cs:11-76](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopFrameFingerprint.cs#L11-L76) |
| 商店 OCR 输入 | 预处理后的字节序列完全相同才复用 | 名字、冻结状态或主题变化 | [S] [ShopReader.cs:163-171](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L163-L171) |
| 经济各 ROI | `(Rectangle, line)` → 像素 + OCR 结果 | 8×8 块平均亮度差 >10/像素；布局（W、H、s）变化时整体清空 | [S] [EconomyReader.cs:52-61](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L52-L61)、[:192-229](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L192-L229) |
| 「就绪」控件 | 右上 32×20 采样点 | 平均差 ≥2 时重新 OCR | [S] [OcrScannerService.cs:665-683](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L665-L683) |
| 开局页标题 | `ScanRegionPixels.Unchanged` | 像素变化 | [S] [InformationScreenDetector.cs:79-88](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenDetector.cs#L79-L88) |
| OCR 引擎内部 | 同一字节数组引用复用原生图像缓冲 | 每 64 次任务清一次 Tasker 缓存 | [S] [MaaOcrEngine.cs:204-244](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L204-L244) |

---

## 5. 单局信息：逐项识别方法

### 5.1 OCR 引擎与通用后处理

- `IOcrEngine` 有三个入口：`RecognizeRegionAsync`（检测 + 识别）、`RecognizeLineAsync`（`only_rec`，用于精确裁好的单行）、`FindCandidateInRegionAsync`（带候选过滤，裁块先双三次放大 2 倍）[S]（[IOcrEngine.cs:15-44](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/IOcrEngine.cs#L15-L44)、[MaaOcrEngine.cs:132-164](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L132-L164)）。
- 引擎级字形替换只有 `榭→谢`、`薩→萨` [S]（[MaaOcrEngine.cs:40-47](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L40-L47)）。各读取器另有局部替换，如商店 `卫成推荐信→卫戍推荐信`、`野繫/野紫→野鬃`、`云边→云迹`、`斯卡菜→斯卡蒂`，标题 `明→盟` [S]（[ShopReader.cs:272](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L272)、[:337-339](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L337-L339)、[InformationScreenDetector.cs:75](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenDetector.cs#L75)）。
- **置信度未被使用**：解析时只取 `text` 和 `box`，忽略 `score`；OCR 异常一律返回空列表 [S]（[MaaOcrEngine.cs:230-233](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L230-L233)、[:321-352](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L321-L352)）。可靠性完全来自 ROI 精度、格式校验和目录约束。
- 启动时用合成中文图预热 4 种输入尺寸 [S]（[MaaOcrEngine.cs:105-129](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaOcrEngine.cs#L105-L129)）。

### 5.2 HUD 数值（`EconomyReader`）

输出 `EconomyReading(Round, Money, Level, UpgradeCost, IsRest)`，另含 `RemainingDeploy`、`RefreshCost`、`Frozen`、`UpgradeProgress`、`IsFinalRound`、`UpgradeButton` [S]（[EconomyReader.cs:9-17](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L9-L17)）。

| 字段 | ROI / 锚点 | 方法与校验 | 来源 |
| --- | --- | --- | --- |
| 回合 | 顶部 `(0.32W, 0, 0.25W, 0.09H)` 整块 OCR，找「回合」标签，再在标签右侧 52s 宽处单行识别数字 | 数字框左边界取本布局下见过的最大值，避免换回合动画把「合」的竖笔读成 1（"2"读成"12"）；`^\d{1,3}$`；超出 1–20 视为 `null`；小分辨率回退 `SmallHudText` | [S] [EconomyReader.cs:30-32](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L30-L32)、[:65-84](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L65-L84)、[:231-232](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L231-L232) |
| 最终回合 | 同上 | 休整期且数字位是 `?`/`？`/`﹖` | [S] [:88](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L88) |
| 阶段（休整/战斗） | 顶部文字含「休息」或「休整」，**或**右上 `(W−300s, 100s, 300s, 160s)` 含「就绪」 | 只用本帧证据补证，不沿用上一帧阶段 | [S] [:85-87](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L85-L87)、[BoardSurfaceReader.cs:8-15](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BoardSurfaceReader.cs#L8-L15) |
| 资金 | 固定框 `(W−130s, H−273s, 65s, 38s)` 单行；可露希尔主题先用金色边框定位 | `^\d{1,3}$` | [S] [:90-95](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L90-L95)、[:184-190](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L184-L190) |
| 商店等级 / 升级价 / 进度 | 在底部 `(0, 0.72H, 0.85W, 0.28H)` 找 `LEVEL`/`LEUEL`/`升级`/`已满级` 作为锚点，在其下读罗马数字（I–VI），价格在固定偏移处，进度用 `^(\d+)/(\d+)$` | 「已满级」直接判为 6 级，升级价为 `null`；锚点位置缓存，像素不变就不再整块 OCR | [S] [:96-167](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L96-L167) |
| 剩余可放置 / 冻结 / 刷新费 | 只在休整期读右下 `(W−475s, H−525s, 475s, 235s)` | 正则 `剩余可放置角色[：:]?(\d+)`；含「解冻」为已冻结，含「冻结」为未冻结，都没有则 `null`；`免费`/`FREE` 记为 0，否则读「刷新」键正上方的费用牌 | [S] [:116-132](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EconomyReader.cs#L116-L132) |
| 生命（顶栏耐久）、结算 | `CollectionHudReader`，以 1280×720 为基准，按颜色比例找血量塔图标；结算页用 `^(?:本局)?{名称}[：:]?([0-9]+)$` | 只在采集和局面接口中使用 | [S] [CollectionHudReader.cs:8](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionHudReader.cs#L8)、[:57-65](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionHudReader.cs#L57-L65)、[:165-175](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionHudReader.cs#L165-L175) |

**回合进入"已确认"的规则**（宿主层）：同一局只直接接受当前回合或下一回合。跳 +2/+3 需要连续 2 帧，其他跳变需要连续 5 帧且持续 ≥3 s [S]（[RoundJumpConfirmation.cs:9-20](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/RoundJumpConfirmation.cs#L9-L20)、[HostApi.BoardRoutes.cs:105-112](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.BoardRoutes.cs#L105-L112)）。采集链路在顶栏 OCR 与已接受回合不一致时，再单独读一次青色回合牌 [S]（[HostApi.Collection.cs:158-160](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Collection.cs#L158-L160)）。

**起始资金确认**：确认换回合的那一帧作为首次读数，需要下一帧给出相同值，且该值不低于本回合见过的最高读数，才写入 `_startMoney` 和学习样本 [S]（[HostApi.Economy.cs:157-170](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L157-L170)）。回合变化本身也要连续 2 帧才生效（`_pendingEconomyRound`）[S]（[:125-135](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L125-L135)）。

### 5.3 商店卡（`ShopReader` + `ShopLayout` + `ShopStateStabilizer`）

- **商店是否展开**：以 OCR 读到右侧「收起」控件为证据，不用"OCR 结果为空"推断收店；可露希尔主题小分辨率时单读控件 [S]（[ShopReader.cs:174-187](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L174-L187)）。另有像素证据：卡身左右长直边明暗差在 20 个采样点中命中 ≥14 [S]（[ShopLayout.cs:51-77](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopLayout.cs#L51-L77)）。
- **卡位几何**：6 个卡位，从右下角锚定，1080p、UI90 下卡距 220 px，卡宽 210 px，三种主题上下边界不同 [S]（[ShopLayout.cs:9-26](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopLayout.cs#L9-L26)）。
- **名称条预处理**：只截名称带，放大 2 倍。对终端和乌萨斯主题再用红通道对比矩阵压掉冻结的蓝色底，并把 6 个卡位**错行**贴到画布上，避免检测器把相邻冻结卡名连成一行 [S]（[ShopReader.cs:100-158](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L100-L158)）。
- **名称匹配**：先对**整个目录**匹配，长名优先，再按追踪名单过滤，防止追踪「维式重锤」时误匹配「终极维式重锤」。单字名需要整段文本等于该字。合并的文本框按字符跨度拆回各卡位。超出商品区横坐标的文本丢弃，防止店主面板被当成单字干员名 [S]（[ShopReader.cs:330-380](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L330-L380)）。
- **漏读补救**：终端主题从右往左找缺名的卡位，排除灰色升级栏和全黑的售出槽后，用 180 px 和 110 px 两种宽度做单行重读 [S]（[:229-280](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L229-L280)）。
- **空槽与价格**：空槽 = 没有名字且像素证据也不显示卡身。价格可选读取，限 1–99 [S]（[:288-311](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L288-L311)）。
- **失败判定**：商店可见但**连续 2 次**名字全空，才报告识别失败 [S]（[:281-282](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopReader.cs#L281-L282)）。
- **稳定集合**：卡位 ID 为 `slot:name`。同一卡**连续 2 次扫描**缺席才移除。商店不可见时整体清空。名称指纹变化时立即移除变化卡位上的标记 [S]（[ShopStateStabilizer.cs:28](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopStateStabilizer.cs#L28)、[:46-93](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopStateStabilizer.cs#L46-L93)、[OcrScannerService.cs:507-522](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L507-L522)）。
- **刷新键**：用户按刷新键（默认 D）时 `Generation++`，清空稳定集合，500 ms 内开始的截图一律丢弃 [S]（[ShopRefreshWindow.cs:11-24](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/ShopRefreshWindow.cs#L11-L24)、[OcrScannerService.cs:69-77](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L69-L77)）。

### 5.4 游戏主题

先看顶栏装饰色，再用回合和阶段文字确认是游戏 HUD。主题切换要求**同一候选连续 3 帧**；未知帧会打断计数，但不清除已确认的主题 [S]（[GameThemeDetector.cs:8-9](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/GameThemeDetector.cs#L8-L9)、[:59-75](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/GameThemeDetector.cs#L59-L75)）。主题决定商店、经济读取器使用的 ROI 和预处理参数。

### 5.5 盟约栏、策略、自选编队、敌人、机变

| 信息 | 方法 | 写入规则 | 来源 |
| --- | --- | --- | --- |
| 顶栏盟约（ID、档位、层数） | 外圈定位，逐项名字 OCR，**罗马数字按竖线条数计数**，层数用 `covenant_bar_digits.json` 字形匹配；联防提示优先检查，避免把队友读数写入本局 | 同一回合每 ≥3 s 读一次；按回合合并，同一回合内新读数覆盖旧读数；`Skipped` 或空结果不覆盖；读不准的那一格保留上次值 | [S] [CovenantBarReader.cs:13-14](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CovenantBarReader.cs#L13-L14)、[:86-99](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CovenantBarReader.cs#L86-L99)、[HostApi.MatchReading.cs:51-69](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L51-L69)、[:120-131](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L120-L131)；[D] README:99 |
| 本局策略 | 右上圆内头像相关性，分数 ≥0.65 且领先第二名 ≥0.15（网格页 0.68/0.10） | 只在 `StrategySource` 为空时识别；手动设置的值不会被识别结果覆盖 | [S] [MatchStrategyReader.cs:54-55](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MatchStrategyReader.cs#L54-L55)、[HostApi.MatchReading.cs:83-87](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L83-L87)、[HostApi.Economy.cs:80](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L80) |
| 自选编队（5/6 阶） | 读取自选编队页 | 只接受带明确最终提示且名单完整的状态；禁用角标遮住名字时，剩余文字唯一才补全（歧义情况留有 TODO） | [S] [CustomPickReader.cs:24-25](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CustomPickReader.cs#L24-L25)、[:88-96](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CustomPickReader.cs#L88-L96)、[HostApi.MatchReading.cs:72-81](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L72-L81) |
| 本回合敌人 | 面板标题模板定位，名单 OCR；名单底边按行间亮度增量判断 | 只在休整期、且回合等于已知经济回合时写入。用户删除的"读到项"进入 `Removed`，之后的识别不会再加回 | [S] [RoundEnemyReader.cs:9-32](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/RoundEnemyReader.cs#L9-L32)、[HostApi.MatchReading.cs:91-106](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L91-L106)、[:145-167](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L145-L167)、[HostApi.RoundEnemies.cs:21-59](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.RoundEnemies.cs#L21-L59) |
| 机变三选一 | 标题颜色预筛；牌名需至少 2 个不同列共线才定位；通用悬赏要求系列名和效果文字中的敌名同时命中 | 交给宿主生成建议 | [S] [AdaptReader.cs:20](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/AdaptReader.cs#L20)、[:58-97](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/AdaptReader.cs#L58-L97) |
| 场上装备 | 读干员详情下方实际显示的装备条目 | 截断或名称不明确时**整条弃用**；列表完整性未证明前，不把可见的前两件当成全部装备 | [S] [FieldEquipmentReader.cs:7](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldEquipmentReader.cs#L7)、[:46-47](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldEquipmentReader.cs#L46-L47) |

### 5.6 开局「确认本局信息」页

- **页面判定**：OCR 标题「确认本局信息」，**且**同一帧内两条标题带分别读到「核心盟约」和「附加盟约」。单人页的附加标题更靠下，另有一套带位 [S]（[InformationScreenDetector.cs:33-66](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenDetector.cs#L33-L66)、[:77-102](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenDetector.cs#L77-L102)）。
- **一次性触发**：同一开局页只自动识别一次。只有连续 ≥2 帧"对局中"画面（顶部有「回合」，底部有「升级」或「已满级」）后才重新武装。开局页连续 3 次不可见时发出 `BanScreenLost` [S]（[InformationScreenState.cs:3-45](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenState.cs#L3-L45)、[InformationScreenDetector.cs:104-113](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenDetector.cs#L104-L113)、[OcrScannerService.cs:93](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L93)、[:863-892](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L863-L892)）。
- **盟约与被禁状态**：先从像素检出图标网格，再 OCR 名字，把名字绑定到最近的图标槽（按行距和半个列距容差）。被禁状态从图标本身读取：绿色主导像素比例 <0.15 判为被禁。实测可用图标为 0.42–0.54，被禁图标为 0.000。没有名字的图标单独报告为 `Unnamed*`，不静默丢弃。缺名的槽位拼成一张竖图，一次 OCR 补读 [S]（[BanCovenantReader.cs:31-40](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanCovenantReader.cs#L31-L40)、[:193-232](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanCovenantReader.cs#L193-L232)、[:236-285](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanCovenantReader.cs#L236-L285)、[:409-423](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanCovenantReader.cs#L409-L423)、[BanIconBrightness.cs:7-25](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanIconBrightness.cs#L7-L25)）。
- **槽数核对**：网格可能漏掉整行，所以不能用检测到的槽数当作盟约总数，改用数据总数核对；**不完整的盟约扫描不会替换已有状态** [S]（[BanScreenAnalyzer.cs:23-29](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanScreenAnalyzer.cs#L23-L29)、[:159-160](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanScreenAnalyzer.cs#L159-L160)）。
- **禁用干员**有两条通道：
  1. 头像通道：定位红色禁用角标，在同星级且属于已知盟约的成员中比较小图相关性。阈值 `MinimumScore 0.58`，同阶唯一候选 0.50，领先量 `MinimumMargin 0.08` [S]（[BanAvatarRecognizer.cs:26-31](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BanAvatarRecognizer.cs#L26-L31)）。
  2. 推算通道：有核心盟约的干员，当且仅当其**全部**核心盟约被禁时判为被禁；没有核心盟约的，看附加盟约是否全部被禁。只对商店池干员（`Obtain is null`）推算 [S]（[OperatorBanCalculator.cs:9-27](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OperatorBanCalculator.cs#L9-L27)）。README 称"宁可漏认也不认错"，只可能是一个人时标「推测」[D]（README:83）。
  - 上游遗留的手动通道使用 MaaFramework FeatureMatch（默认 `SIFT`，特征点 ≥4，KNN 比 0.6；注释推荐 BRISK，与默认值不一致）[S]（[MaaBanIconMatcher.cs:18-36](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/MaaBanIconMatcher.cs#L18-L36)、[OcrScannerService.cs:752-847](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L752-L847)）。
- **敌方领袖与特训敌人**：OCR 右栏，排除竖排账号水印，修正「方→万」误读 [S]（[EnemyRecognizer.cs:12-36](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EnemyRecognizer.cs#L12-L36)、[:81](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/EnemyRecognizer.cs#L81)）。
- **模式名**：左上 OCR 去掉空白后与目录**精确相等**，不做纠错或模糊匹配 [S]（[InformationScreenDetector.cs:13-20](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/InformationScreenDetector.cs#L13-L20)）。

### 5.7 场上占用与地图

- `FieldReader` 按格读取阶数角标（模板 `tier-1..6.png`），再用身体轮廓证据补证低矮干员。棋盘按短边等比居中显示；第 4 行（最底一行）只放装备，不生成干员观测 [S]（[FieldReader.cs:14](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldReader.cs#L14)、[:170](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldReader.cs#L170)、[:280-300](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldReader.cs#L280-L300)）。
- **地图与镜头**：用地图颜色指纹拟合投影（缩放和平移两级网格搜索）。普通回合截尾距离 ≤11、首领回合 ≤40 才算匹配。与第二候选地图的差距 <5 时走颜色偏移复核。防守门的位置用于判断玩家在哪一侧 [S]（[BoardRecognizer.cs:85-118](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/BoardRecognizer.cs#L85-L118)）。
- **观测语义**：`FieldObservation.Cells` 中**缺失的格子 = 本帧不可见**，**值为 0 = 明确的空格**；拖动期间冻结占用 [S]（[FieldState.cs:19-27](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/FieldState.cs#L19-L27)）。

---

## 6. 场上认人：`FieldTracker` 状态机

`FieldTracker` 只消费观测，不接触截图、OCR、时钟或存储 [S]（[FieldTracker.cs:6](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L6)）。这个分层便于离线重放测试（仓库有 123 个 TestData 文件和录屏重放脚本 `scripts/prepare-scan-replay.py`）[S]。

### 6.1 坐标与状态

- 棋盘格 `board` 为 col 0–6、row 0–4，整备区 `bench` 为 col 1–10、row 0。禁放格由当期地图判定 [S]（[FieldTracker.cs:70-77](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L70-L77)）。
- `FieldUnit(Zone, Col, Row, Tier, Operator, Source)`，带 `Status ∈ {unknown, pending, auto, sure}`、前 3 名 `Candidates`、`Elite`、`Equipment` [S]（[FieldState.cs:5-11](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/FieldState.cs#L5-L11)、[FieldIdentity.cs:6-11](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/FieldIdentity.cs#L6-L11)）。`Source ∈ {sprite, drag, manual, inferred, panel}`[S]。
- 事件日志 `FieldEvent(At, Kind ∈ {move, sell, lost, gain, …}, Operator, From, To)`，只保留最近 20 条 [S]（[FieldTracker.cs:353-364](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L353-L364)）。
- 本局名单 `Roster`：记录每个出现过的干员及来源（`strategy`/`custom`/`equipment`/`ethan`/`dispatch`/`manual`）和 `Sold` 标记，用来限定身份候选池 [S]（[FieldTracker.Identity.cs:48-63](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L48-L63)、[:99-113](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L99-L113)）。

### 6.2 何时重新识别（触发器）

满足任一条件才跑身份流程：状态为空、刚打完一场战斗、回合变化、资金变化、打开面板或开始拖动、**某格占用连续 2 帧一致地变化** [S]（[FieldTracker.Triggers.cs:16-33](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Triggers.cs#L16-L33)）。不触发时仍累计连续空扫描次数，让旧的漏读身份能够过期 [S]（[:26-30](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Triggers.cs#L26-L30)）。

### 6.3 事件推断（不靠认脸也能维持身份）

[S]（[FieldTracker.cs:96-278](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L96-L278)、[FieldTracker.Identity.cs:227-297](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L227-L297)）

- **拖动**：拖动面板给出名字。一格消失、一格出现、阶数相同且资金没有增加，判为移动；一格消失且资金增加，判为卖出；两格阶数互换，判为交换。
- **同阶歧义**：3 名以上同阶干员换位且占用不变时，角标无法定位交换双方。代码清除该阶所有身份，**不编造移动事件**（标有 `TODO(design)`）（[FieldTracker.cs:217-235](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L217-L235)）。
- **三合一**：两份同名同阶消失、另一格升一阶，视为合成；消耗的两份不再分配给新格，装备沿用原格（[FieldTracker.Identity.cs:231-234](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L231-L234)、[FieldTracker.cs:264-269](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L264-L269)）。
- **资金增加**是卖出证据，消失的格不再解释为移动（[FieldTracker.Identity.cs:235-245](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L235-L245)）。
- **配对移动**：对同阶的所有"起点 → 终点"边按图块相似度降序排序，贪心配对，每个起点和终点只用一次（[:249-272](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L249-L272)）。
- **漏读恢复**：消失的格进入 `_missing`。2 次扫描内或 3 s 内在原格以同阶重新出现，就原样恢复身份（连 pending 候选一起保留）（[:281-297](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L281-L297)）。
- **同名多份**：只删除本帧**明确看到为空**的旧格；被挡住或在画面外的格子不在 `Cells` 中，不能当空格删除（[FieldTracker.cs:280-310](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L280-L310)）。
- **装备写入**：同名多份时不写，因为缺少"哪一格被选中"的证据（[FieldTracker.cs:341-351](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L341-L351)）。

### 6.4 身份识别：模板 + 本局学习 + 神经网络

| 组成 | 细节 | 来源 |
| --- | --- | --- |
| 候选池 | 目录内同阶干员，排除本局被禁的，自选干员只取本局实际选中的，再加上本局名单中的赠送或召出来源 | [S] [FieldTracker.Identity.cs:15-23](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L15-L23) |
| 冻结模板 | Spine 渲染的小人模板，含全部皮肤、镜像，3 档物理尺寸（97/100/103），按脚点锚定搜索；`TM_CCOEFF_NORMED` 加掩码，遮挡区域排除；最终分数 `0.75·corr + 0.25·(1−平均色差)` | [S] [SpriteMatcher.cs:77-99](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteMatcher.cs#L77-L99)、[:211-231](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteMatcher.cs#L211-L231)、[:272](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteMatcher.cs#L272)；[D] README:219 |
| 本局个人模板 | 状态为 `auto`/`sure` 的图块记入 `_learned`，每名干员最多 6 张；相似度 ≥0.92 视为同一张；手动纠正时替换相似的旧自动模板；比对用中心 80×136 区域、5 个尺度、±8 px | [S] [FieldTracker.Identity.cs:25](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L25)、[:115-128](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L115-L128)、[:428-448](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L428-L448)、[SpriteMatcher.cs:236-270](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteMatcher.cs#L236-L270) |
| 神经网络 | OpenCV DNN 读 ONNX，输入 180×204 BGR 缩放到 160×192；`Net` 对象池化以支持并行；Softmax 概率以权重 0.1 与模板分融合；模型类别外的新干员保留纯模板分 | [S] [SpriteModelMatcher.cs:11](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L11)、[:36-52](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L36-L52)、[:99-119](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L99-L119) |
| 模型预筛 | 遮挡率 <20% 时，模型取前 4 名再比模板（训练侧 271 条答案的最小完整召回 K=4）；若干外观相近的组合强制补入；遮挡率 ≥20% 时保留同阶全部候选 | [S] [FieldTracker.Identity.cs:411-414](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L411-L414)、[SpriteModelMatcher.cs:74-86](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L74-L86) |
| 快速确认 | 模型首名概率 ≥0.99（以候选为分母），且冻结模板复核首名一致、分数 ≥0.4、分差 ≥ 模板阈值，直接确认 | [S] [FieldTracker.Identity.cs:399-409](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L399-L409)、[SpriteModelMatcher.cs:88-89](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L88-L89) |
| 自动填入阈值 | 首名与次名分差 ≥ `AutoFillGap` 时状态为 `auto`，否则为 `pending`。纯模板为 0.04593，有模型时为 0.09622（注释说明由两局跨局预测校准）；模型以 ≥0.9 概率支持首名时退回模板阈值 | [S] [SpriteMatcher.cs:19](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteMatcher.cs#L19)、[SpriteModelMatcher.cs:12-13](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/SpriteModelMatcher.cs#L12-L13)、[FieldTracker.Identity.cs:199-208](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L199-L208) |
| 强证据优先 | 拖动面板或手动指认的身份为 `sure`，强制重认时也不被模板覆盖 | [S] [FieldTracker.Identity.cs:166-185](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L166-L185) |
| 并行 | 同一排的纯比对用 `Parallel.For` 预计算，按遮挡顺序依次应用 | [S] [FieldTracker.Identity.cs:348-374](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.Identity.cs#L348-L374) |

模型训练代码 `tools/sprite-model/` 在 ASSETS 中被提及，但**不在本仓库中**。训练数据是渲染小人贴到录屏背景上的合成图，另有少量按拖动面板名和唯一商店卡自动标注的录屏裁块 [D]（ASSETS:89）。

### 6.5 自身动作后的推断状态

执行买入、移动、卖出等控制动作后，宿主把动作投影到动作前的场面上，用 `ApplyInferredChanges` 写入推断状态，等识别给出新证据后再替换。刷新之前的买入不套用到刷新后的新卡上 [S]（[HostApi.ActionState.cs:98-123](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.ActionState.cs#L98-L123)、[FieldTracker.cs:41-68](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L41-L68)）。

---

## 7. 状态管理：数据结构、对局边界与一致性

### 7.1 三层状态

| 层 | 类型 | 作用 | 来源 |
| --- | --- | --- | --- |
| 原始读数（局面观测） | `EconomyReading`、`ShopItem`、`FieldObservation`、`CovenantBarReading` … | 单帧结果，不跨帧保存语义 | [S] 见第 5 节 |
| 宿主聚合 | `MatchInfo`（不可变 record，用 `with` 更新）：盟约、禁用、首领、敌人类型、模式、单人标记、经济、策略及其来源、本回合敌人、自选、盟约栏、机变建议；`Source ∈ {none, recognized, manual}` | 界面和历史记录的主状态 | [S] [BridgeModels.cs:116-139](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/BridgeModels.cs#L116-L139) |
| 导出局面 | `MatchState`，每个字段是 `MatchFact<T>`；`MatchDecision`（买、卖、刷新、冻结、升级、移动、掉血、漏怪、到达回合、是否通关）；`MatchStep(State, Decision, EndState)` | 决策模型输入、本地 HTTP 接口、采集 | [S] [MatchState.cs:58-116](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/MatchState.cs#L58-L116)、[match-state.schema.json](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/data/schemas/match-state.schema.json) |

上游遗留的 `GameState`（`CurrentRound`、`Gold`、`FieldOperators` …）只被旧 ViewModel 读取；宿主中实际只用到 `ShopItems` [S]（[GameState.cs:1-25](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/GameState/GameState.cs#L1-L25)、[OcrScannerService.cs:690](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/OcrScannerService.cs#L690)）。

### 7.2 来源标签与"未知 ≠ 默认值"

- `MatchFact<T>.Unknown = ("unknown", default)`；`Of(null)` 自动变为 Unknown；**空数组 = 明确观察到没有** [S]（[MatchState.cs:3-9](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/MatchState.cs#L3-L9)）。Schema 中 `source` 枚举为 `read`/`inferred`/`confirmed`，`unknown` 另行定义 [S]（[match-state.schema.json:6](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/data/schemas/match-state.schema.json#L6)）。
- 映射规则 [S]（[HostApi.MatchState.cs:77-137](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchState.cs#L77-L137)）：
  - 场上干员：`manual → confirmed`，`panel → read`，其余为 `inferred`；**只有 `sure`/`auto` 状态才输出干员身份**，`pending` 输出为未知。
  - 禁用干员：手动标记为 `confirmed`，头像读到为 `read`，盟约推算为 `inferred`。
  - 难度、卡牌种类和阶数、游戏数据版本：都是 `inferred`。
  - 自选干员卡的阶数：只有在本局自选中能唯一确定时才给出。
- **回合一致性过滤**：以当前回合为准，丢弃回合号不一致的场面、休整读数和经济读数；HP 也必须是同一回合的读数 [S]（[HostApi.MatchState.cs:63-66](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchState.cs#L63-L66)、[:131](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchState.cs#L131)）。
- `MatchStep` 的注释明确说明：`State` 是**期初可知的输入**，休整末帧另存为 `EndState`，避免动作和结算信息混入期初输入 [S]（[MatchState.cs:110-111](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Models/MatchState.cs#L110-L111)）。

### 7.3 对局边界：何时视为新局、何时重置

- 再次识别开局信息时，满足任一条件即判为新局：明确的开局页、首领变化、特训敌人集合变化，或出现新盟约、已读盟约的状态变化。滚动只会减少可见盟约，所以"少了盟约"不算变化 [S]（[HostApi.Recognition.cs:172-182](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Recognition.cs#L172-L182)）。
- 判为新局时：结束上一条历史记录，清空商店历史、头像禁用、手动禁用、禁用分组，以及策略、敌人、机变、自选、经济；否则与已有读数合并 [S]（[:184-210](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Recognition.cs#L184-L210)）。
- 经济层观察到"回合 1 且之前回合 >1"时，也开始新的历史记录 [S]（[HostApi.Economy.cs:136-140](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L136-L140)）。
- **异步写入的代际保护**：读取开始时记下 `_matchReadingGeneration` 和 `_activeRecord`，结果返回时两者都没变才写入，防止上一局的慢 OCR 污染新局 [S]（[HostApi.MatchReading.cs:49-50](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L49-L50)、[:65](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L65)、[:104](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L104)、[:109-118](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L109-L118)）。
- 战斗阶段：`FieldTracker` 标记 `_battle`，清空拖动与触发状态，盟约读数顺延到下一次休整 [S]（[FieldTracker.cs:98](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L98)、[HostApi.MatchReading.cs:47-48](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.MatchReading.cs#L47-L48)）。

### 7.4 阶段与回合标识（供外部决策程序消费）

宿主维护 `_phase ∈ {unknown, battle, rest, adapt, over, …}`，每进入一个新的决策阶段就生成 `turnId = r{回合}-{阶段}-{序号}` [S]（[HostApi.Turn.cs:40-75](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Turn.cs#L40-L75)）。

本地 HTTP 接口只监听 `127.0.0.1`，端口和令牌写入本地文件 [S]（[LocalHttpServer.cs:35-37](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/LocalHttpServer.cs#L35-L37)）。接口包括：

- `GET /v1/state`：返回 `MatchState`。
- `GET /v1/turn?after=&wait=`：长轮询到 `turnId` 变化；休整期场上结果最多再等 4 s，超时返回 `fieldReason`。
- `GET /v1/schedule`：每回合是否首领回合、是否机变回合、可能出现的敌人。

[S]（[HostApi.LocalApi.cs:101-122](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.LocalApi.cs#L101-L122)、[HostApi.Turn.cs:16-31](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Turn.cs#L16-L31)、[:77-110](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Turn.cs#L77-L110)、[HostApi.Field.cs:67-68](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Field.cs#L67-L68)）。识别处于错误状态时，这些接口返回 503 [S]（[HostApi.LocalApi.cs:105-106](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.LocalApi.cs#L105-L106)）。

### 7.5 经济预测

`Predict` 按以下方式计算下回合资金：

- 基础：基础资金表 + 收入来源（`each` 每回合、`once` 仅下一回合）+ 本回合实测起始资金与表值之差（视为额外收入，下限 0）。
- 策略特例（`EconomyRule`）：`band_cannot` 资金结转（≥5 时 +1）；`band_lmlee` 延迟到第 3 回合合计；部分策略标为随机，不纳入学习。

[S]（[HostApi.Economy.cs:48-56](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L48-L56)、[:95-111](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Economy.cs#L95-L111)）

---

## 8. 持久化与日志

| 类别 | 路径与格式 | 保留策略 | 来源 |
| --- | --- | --- | --- |
| 对局记录 | `history.json`：`MatchRecord(Id, Time, Local, Skland)`；`Local` 含模式、单人、策略、盟约、禁用、首领、**目标阵容的深拷贝快照**、每回合起始资金、最后回合、最后出现时间 | 永久；对外展示时只保留回合 1–15 | [S] [HostApi.History.cs:7-10](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.History.cs#L7-L10)、[:54-68](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.History.cs#L54-L68)、[:99-107](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.History.cs#L99-L107) |
| 外部战绩合并 | 森空岛记录按"单人/联机一致，且结束时间落在本地开局到最后出现 +30 min 之间"匹配，选开始最晚的一条 | — | [S] [:120-143](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.History.cs#L120-L143) |
| 识别失败现场 | `diagnostics/<UTC时间>-<guid>.png/.json`：截图缩到长边 ≤1920，JSON 含原因、尺寸、来源、UI 缩放、OCR 步骤；路径和令牌脱敏 | 最多 10 组 | [S] [DiagnosticsStore.cs:48-77](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/DiagnosticsStore.cs#L48-L77)、[:133-143](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/DiagnosticsStore.cs#L133-L143)、[:164-172](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/DiagnosticsStore.cs#L164-L172) |
| 棋盘匹配失败 | `diagnostics/board/*.png/.json`：地图、镜头、分数、分差、拒绝原因 | 每个"回合 × 镜头"最多 3 张，总共最多 30 组 | [S] [DiagnosticsStore.cs:22-47](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/DiagnosticsStore.cs#L22-L47) |
| 诊断包导出 | zip：`logs/*.log` 和 `diagnostics/**`；设置**按白名单**导出；系统信息按白名单导出 | 用户手动导出 | [S] [DiagnosticsStore.cs:79-131](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/DiagnosticsStore.cs#L79-L131) |
| 运行日志 | `logs/host.log`，滚动保留 `host.1..4.log`；场上识别逐帧输出 35+10 格的"名字(来源, 分数)"，与上一行相同时去重 | 5 份 | [S] [AppLogger.cs:25](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/AppLogger.cs#L25)、[:81-87](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/AppLogger.cs#L81-L87)、[App.xaml.cs:121-122](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/App.xaml.cs#L121-L122)、[FieldTracker.cs:315-339](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L315-L339) |
| **采集包**（可选，设置项「帮助改进识别」） | `collect/<对局ID>/`，见下文 | **只保留最近 3 局** | [S] [HostApi.Collection.cs:34](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Collection.cs#L34)、[CollectionStore.cs:124-128](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L124-L128) |

**采集包结构**（`format: "stronghold-field-collection"`，`version: 2`）[S]：

- `meta.json`：对局摘要，以及 `context`（产品版本、**识别资源哈希**（模型、类别表、模板包）、CPU、主题、模式、盟约、禁用、策略、自选、首领、我的干员皮肤、UI 缩放）（[CollectionStore.cs:133-143](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L133-L143)、[HostApi.Collection.cs:38-43](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Collection.cs#L38-L43)、[:107-130](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Collection.cs#L107-L130)）。
- `log.jsonl.gz`：追加写入的 gzip JSONL，每行 `{at, kind, data}`。`kind` 包括 `scan`（格子占用、几何、脚点、商店、资金、拖动或面板干员）、`comparison`（每个图块前 5 名候选的模板分、模型概率、融合分）、`event`、`decisions`、`panel`、`crop`、`recognize`（[CollectionStore.cs:218](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L218)、[:262-269](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L262-L269)、[HostApi.Collection.cs:134-148](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Collection.cs#L134-L148)、[:194-229](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Collection.cs#L194-L229)）。
- 图片：
  - `frames/` 缩到 1920 宽，JPEG 质量 90；
  - `raw/` 每局首个休整帧的原尺寸 PNG；
  - `crops/` 识别裁块；
  - `round-frames/NN-{rest-start,rest-end,enemies}.jpg` 缩到 1280 宽，JPEG 质量 85；
  - 定时帧 120 s 一张，包超过 40 MB 后改为 600 s。
  - 文件名为 `相对开局秒数-序号-原因`。
  - [S]（[CollectionStore.cs:222-261](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L222-L261)、[CollectionRounds.cs:50-60](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionRounds.cs#L50-L60)）
- `rounds.jsonl`：每回合一行，包括模式、地图、首领、敌人、策略、盟约、禁用、休整首帧与末帧的 `hp/money/level`、`hpChange`（下回合首帧减本回合末帧，跳回合不算）、开店快照 `openingShop`（固定卡位 0–5）、`refreshes` 和 `purchases`（只统计"资金减少 + 卡面变化"支持的情况，**可能漏记**）、`upgraded`、休整末阵容（含 `confirmed` 标记）。每次整体写 `.tmp` 后 `Move` 覆盖（[CollectionRounds.cs:16-41](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionRounds.cs#L16-L41)、[:62-134](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionRounds.cs#L62-L134)、[:179-185](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionRounds.cs#L179-L185)）。
- `result.json`：结算证据（到达回合、是否通关、最终 HP、奖杯、评分、名次），各字段取新旧证据的并集（[CollectionRounds.cs:187-200](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionRounds.cs#L187-L200)）。
- 导出 zip 时附带一份字段说明「说明.txt」，**只在本机导出，不自动上传**（[CollectionStore.cs:179-207](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L179-L207)）。
- 写盘在单消费者任务链中完成，扫描线程只交付快照。IO 和编码失败静默跳过，不重试；开关切换时用 `_generation` 作废已排队的旧写入（[CollectionStore.cs:13](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L13)、[:63-75](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L63-L75)、[:100-131](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/CollectionStore.cs#L100-L131)）。

---

## 9. 决策层如何消费信息（简述）

- **商店决策模型**：ONNX 模型 `data/models/garrison-sp3/sp3.onnx`，来自 CarlosDJY/garrison-rl v0.1 [D]（ASSETS:96）。`ShopPolicy.Encode(MatchState, ShopContext)` 把局面编码成张量 [S]（[ShopPolicy.cs:78-100](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/ShopPolicy.cs#L78-L100)）。缺少的输入分两类：
  - **阻断项**（`Block`）：模式、游戏数据版本、经济、hp、场面、干员身份。缺任一项，模型不给出建议（`unavailable`）。
  - **缺失项**（`Missing`）：可降级运行，但会随建议一起返回，如 `equipment`、`elite`、`frozen`、`covenantLayers`、`battleHpHistory` 等 20 余项。
  - 首选动作不在 buy/refresh/upgrade 之内时，同样返回 `unavailable`。
  - [S]（[ShopPolicy.cs:81-182](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/ShopPolicy.cs#L81-L182)、[:282-291](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/ShopPolicy.cs#L282-L291)）
- **其他决策**：策略推荐和机变推荐使用 `data/decision/*.json`（树模型节点 `StrategyNode(Key, Threshold, Left, Right, Value)`），同样受 `gameDataVersion` 门槛约束 [S]（[HostApi.Strategy.cs:16](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Strategy.cs#L16)、[:62](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Strategy.cs#L62)、[HostApi.Adapt.cs:64](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.Adapt.cs#L64)）。站位推荐由 `PlacementPlanner` 和 `ClearSimulator` 战斗模拟给出（约 5000 行，不在本文范围）[S]。
- **站位动作的新鲜度校验**：生成站位动作时要求 `plan.BasedOn == field.UpdatedAt`，场上状态变化后旧方案作废 [S]（[HostApi.LocalApi.cs:37-44](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/StrongholdAssistant.Host/HostApi.LocalApi.cs#L37-L44)）。

---

## 10. 未发现、未核实与已知缺口

**未发现（代码中不存在）**：

- 没有任何 OCR **置信度**参与判定（见 5.1）。
- 没有"随机抽样人工复核"或识别结果跨源交叉验证的通用框架。交叉验证只在具体字段上零散存在：资金增加用作卖出证据、阶段由文字或就绪控件双源补证、模型首名由冻结模板复核、采集链路在回合不一致时单读回合牌。
- 读取全局信息时不读游戏内存，也不走官方 API（README 声明，代码中未见相关调用）[D][S]。
- 没有原始截图的**全量**持久化。采集包是可选的，会降采样为 JPEG 并只保留 3 局；诊断截图是限额保留的失败现场。

**未核实**：

- 模型训练代码 `tools/sprite-model/` 不在仓库中，校准常数 `AutoFillGap = 0.09622`（"两局跨局预测"）和 `K=4`（"271 条答案"）无法复现 [D][S]。
- 浅克隆只有 HEAD，未逐提交核对各阈值的引入原因；第 6 节中的数值都按 HEAD 原样引用。
- `CollectionHudReader`（HP、结算）、`SmallHudText`、`BoardRecognizer` 投影拟合、`FieldReader` 角标细节只读了关键段落，未逐行精读。
- README 中的"已验证分辨率"、"宁可漏认也不认错"等属于作者陈述，本次未运行验证。
- 已知缺口（作者在代码中留的 TODO 或 issue 回复）：3 名以上同阶交换无法定位（[FieldTracker.cs:232](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldTracker.cs#L232)）；自选卡名被禁用图标遮挡时有歧义（[CustomPickReader.cs:96](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/CustomPickReader.cs#L96)）；装备列表超出屏幕（[FieldEquipmentReader.cs:46](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/src/ASPAssistant.Core/Services/FieldEquipmentReader.cs#L46)）；商店展开或收起切换镜头的帧仍会漏检，部分角标被人物轮廓检查误滤 [I]（issue #8 作者回复）。

---

## 11. 对本项目的启示（**建议**，非事实）

以下建议对照本项目当前阶段：WGC 截图与持久化已完成，下一步是状态提取、缓存更新和策略执行。

**值得借鉴**

1. **字段级来源标签**。把 `MatchFact<T>{source, value}` 的思路落到本项目的"局面观测 → 已确认状态"上。C++ 可以用 `std::optional<T>` 加枚举 `Source{Read, Inferred, Confirmed}`，并在存档 Schema 中强制每个字段都带来源。同时沿用"`null` = 未知，空数组 = 确认没有"的约定。这与 MAA 精读中"未知 ≠ 默认值"的结论一致。
2. **按回合号做一致性过滤**。组装已确认状态时，丢弃回合号与当前回合不一致的分量（7.2），代价低、收益明确。
3. **把观测与跟踪分开**。`FieldTracker` 不接触截图和时钟，只消费 `FieldObservation`，因此可以用录屏离线重放测试。本项目保留原始截图与来源关联的目标正好适合这种结构：读取器的输入是"帧 + 帧元数据"，跟踪器的输入是"观测 + 时间戳"，两者都能从存档重放。
4. **观测中区分"不可见"和"空"**：缺键表示没看到，0 表示看到了是空。这条规则直接决定被遮挡的格子能否保留旧身份。
5. **用"连续 N 帧"规则确认状态**，并按风险选取 N：回合跳变 2 或 5 帧、主题 3 帧、商店卡消失 2 次扫描、起始资金同值 2 帧。建议把这些 N 做成每个字段的配置，并写入存档元数据，便于重新分析时复现。
6. **用像素指纹做增量 OCR**。名称条梯度指纹、ROI 的 8×8 块亮度差、就绪控件采样。这几种方法实现简单，能把 OCR 调用压到"画面确实变化时才调用"。代价是阈值需要按主题和分辨率标定（见下文风险）。
7. **用代际计数器保护异步写入**（`generation` + `activeRecord`），防止上一局的慢读数写进新局。本项目如果把识别放到工作线程，应该从一开始就加这层保护。
8. **截图新鲜度检测**：对 WGC 帧做哈希，连续 N 秒不变就视为陈旧帧。本项目已实现 WGC，可以评估是否需要同类检测（取决于所用 WGC 封装是否提供帧时间戳）。另外要注意 issue #8 的 DPI 元数据陷阱：任何位图复制都应按显式像素矩形进行。
9. **采集包格式**（`rounds.jsonl` 每回合一行，`log.jsonl.gz` 事件流，关键帧按"回合-用途"命名，`meta.json` 记录资源哈希）可以作为本项目存档格式设计的参考样本。其中"资源哈希写入元数据"这一点，正好满足本项目"兼容格式的存档可供后续重新分析"的需求。
10. **知识快照版本化**：静态数据固定到上游提交，按 `AUTOCHESS` 活动表选赛季，赛季标识同时作为模型和决策的版本门槛。这与 GLOSSARY 中"知识快照的标识不等同于客户端构建号"的定义一致，可以直接采用同一数据源和选择规则（需另行核验该上游仓库当前状态）。

**应避免或谨慎**

1. **丢弃 OCR 置信度**。它的可靠性完全依赖 ROI 精度和格式正则。本项目计划用 LLM 做少量 OCR、用本地网络做视觉识别，建议保留各识别器的分数或 logits，作为局面观测的一部分写入存档。
2. **硬编码颜色阈值和像素坐标遍布各处**（如 `c.R > 160 && c.G > 95`、`gold >= 35`、各主题的上下边界常数）。它支持三套主题和 UI 90–100 缩放，代价是大量分支和维护成本。建议本项目把几何标定集中成数据（按主题和缩放分表），代码只保留算法。
3. **手写字形纠错表**（`斯卡菜→斯卡蒂` 等）只能覆盖已见过的错误。若沿用同类 OCR，应改为"在目录候选内做受约束匹配"（它的商店匹配本身就是这样做的），纠错表只作补充。
4. **它面向"辅助人类"，大量不确定状态交给用户点选**（`pending` + 前 3 名候选）。本项目策略程序自动决策时没有这个兜底。需要预先设计 `pending` 状态在决策层的语义：视为未知并拒绝依赖它的动作，还是按候选分布决策。决策层的"阻断项/缺失项"二分（第 9 节）可以作为参考。
5. **同阶多人交换、三合一、赠送来源推断**依赖拖动面板、资金变化等辅助证据。本项目当前阶段不发送游戏输入，没有"自身动作投影"这一证据源，场上身份的连续性会比它更难维持。建议早期接受"同阶歧义时清除身份"的保守策略，不要编造事件。
6. **扫描间隔、阈值都是经验值**，且只在作者的样本上校准（例如 `AutoFillGap` 来自"两局"）。不要直接搬用这些数值，应以本项目自己的存档样本重新标定。

---

## 12. 来源

一手（LBEILC/StrongholdAssistant，`12a980e6c8ca4c1f362846487bb092f25f5c95b0`）：

- 仓库：<https://github.com/LBEILC/StrongholdAssistant/tree/12a980e6c8ca4c1f362846487bb092f25f5c95b0>
- 文档：[README.md](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/README.md)、[ASSETS.md](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/ASSETS.md)、[NOTICE](https://github.com/LBEILC/StrongholdAssistant/blob/12a980e6c8ca4c1f362846487bb092f25f5c95b0/NOTICE)
- 识别核心：`src/ASPAssistant.Core/Services/*`（`OcrScannerService`、`ScreenCaptureService`、`PcWindowCapture`、`GameUiScale`、`EconomyReader`、`ShopReader`、`ShopLayout`、`ShopStateStabilizer`、`ShopFrameFingerprint`、`ShopRefreshWindow`、`ScanHudPixels`、`InformationScreenDetector`、`InformationScreenState`、`BanCovenantReader`、`BanIconBrightness`、`BanAvatarRecognizer`、`OperatorBanCalculator`、`MaaBanIconMatcher`、`MaaOcrEngine`、`CovenantBarReader`、`MatchStrategyReader`、`CustomPickReader`、`RoundEnemyReader`、`AdaptReader`、`GameThemeDetector`、`FieldReader`、`FieldTracker*`、`SpriteMatcher*`、`SpriteModelMatcher`、`BoardRecognizer`、`FieldEquipmentReader`）
- 模型：`src/ASPAssistant.Core/Models/{MatchState,FieldState,FieldIdentity}.cs`、`data/schemas/match-state.schema.json`
- 宿主：`src/StrongholdAssistant.Host/HostApi.{cs,MatchState,Recognition,Economy,IncomeSharing,History,MatchReading,RoundEnemies,Turn,LocalApi,ActionState,Collection,Strategy}.cs`、`CollectionStore.cs`、`CollectionRounds.cs`、`DiagnosticsStore.cs`、`RoundJumpConfirmation.cs`、`ShopPolicy.cs`、`BridgeModels.cs`
- 数据管线：`scripts/gamedata/{source,update}.py`、`scripts/gamedata/upstream.json`、`data/*.json`
- Issue：[#1](https://github.com/LBEILC/StrongholdAssistant/issues/1)（窗口被压成非 16:9 导致读不全）、[#8](https://github.com/LBEILC/StrongholdAssistant/issues/8)（DPI 元数据导致像素错位、m11 漏检）

上游与数据来源（本文未核验，仅转述仓库中的说明）：

- bingyunhe/asp-assistant-arknights、Moonfair/ASP_Assistant（识别与数据的上游）
- Kengxxiao/ArknightsGameData（静态表，固定提交 `9a71210244df6a1db918b9637a43418c4727a5fd`）
- PRTS Spine 资源（小人模板）、yuanyan3060/ArknightsGameResource（头像）、CarlosDJY/garrison-rl（商店模型）
