# Stronghold-Protocol-Next
[English](README.en.md) | 简体中文

独立的离线静态知识能力支持 [SQLite 构建与只读 SQL 查询](docs/static-knowledge-sqlite.md)，既有 [JSON 静态知识快照](docs/static-knowledge.md) 入口继续保留；与截图、OCR 和局面记录分离。

明日方舟 PC 端「卫戍协议-规程」研究工具。当前提供单次、只读的 Windows Graphics Capture (WGC) 窗口截图与原图归档；另提供有限范围的离线分类与字段识别；不发送游戏输入，不实现策略或周期调度。

## 构建与离线检查

静态知识的统一离线检查入口：`pwsh -File scripts/check-knowledge.ps1`。它执行 Python 语法与空白检查、JSON/SQLite 合成测试，并将检查前后源码 SHA256 写入 `build/knowledge-checks.json`；源码变化使该批次验收失败。`-StaticOnly` 仅执行静态检查。依赖使用 `python -m pip install -r scripts/knowledge-requirements.txt` 安装。GitHub Actions 使用相同入口；本地执行不读取屏幕。原生截图检查仍使用下述命令。

环境为 Windows x64、Visual Studio 2022 MSVC v143、Windows SDK 10.0.26100.0 和 PowerShell。构建使用 Visual Studio Installer 的 `vswhere` 定位 MSBuild，不修改 PATH 或其他全局设置。

```powershell
.\scripts\build.ps1 -Test
```

`-Test` 执行合成图、模拟窗口状态和工作进程监督的离线检查，不读取屏幕或操作游戏；脚本还独立解析 10 份合成归档的 JSON。检查素材保存在 `build/` 下，命令结束时会显示目录。该检查不等价于实机截图验收。构建输出及默认截图目录 `captures/` 被 Git 忽略。

可在本地启用提交前检查。Hook 先检查暂存区的空白错误，再构建当前工作树并运行同一套离线测试。

```powershell
git config --local core.hooksPath .githooks
```

WGC 支持性探测：

```powershell
.\build\x64\Release\stronghold-capture.exe --check-backend
```

此命令只查询 Windows 是否支持 WGC，不绑定游戏窗口、不创建截图会话，也不采集图像。

Release x64 构建与离线检查可用 `scripts/build.ps1 -Test` 复现，检查项数以脚本输出为准；这些检查不操作游戏。受限的执行环境（例如沙箱）中，`--check-backend` 可能返回 `wgc_hresult` / `0x80070005`，发生在创建采集会话之前。在普通桌面环境中，WGC 后端已于 2026-11-20 以 2560×1440 录完一整局，共 1957 帧。

## 单次截图

```powershell
.\build\x64\Release\stronghold-capture.exe capture --output .\captures
```

可用参数：

- `--hwnd <十进制|0x十六进制>`：指定窗口句柄；仍须通过游戏窗口筛选。
- `--method auto|wgc`：`auto` 当前也使用 WGC；`wgc` 显式指定同一后端。

命令不会等待或激活前台窗口。窗口须未最小化、可见、完整位于实际显示器区域、判定为不透明且无已知遮挡。采集期间父进程约每秒复核，并在开始、采集后及发布前检查窗口条件；检测到条件变化即取消并清理未发布的临时目录。忙碌或 500 ms 启动间隔未到时立即返回 `capture_busy` / `capture_throttled` 和 `retry_after_ms`，不排队。这个限流只在当前进程内共享；独立 CLI 进程没有共同 gate，也没有应用单实例锁。

采集不改变游戏窗口焦点、位置、尺寸或透明度，不注入输入。WGC 的系统默认捕获边框策略保持不变，Windows 可能显示捕获提示边框；鼠标指针不进入图像。

每张完成采集的图像都会归档为 GUID 目录中的 `raw.png` 与 UTF-8 `metadata.json`，包括 PNG 编码期间画面年龄超过 1 秒的情形。metadata 的 `frame_age_ms_at_archive_check` / `frame_freshness` 在 PNG 编码后、写入 metadata 前检查；CLI 返回的 `frame_age_ms_at_delivery_check` / `frame_freshness_at_delivery_check` 在发布后再次检查。因此 metadata 仍可标 `fresh`，而 CLI 交付检查因后续元数据写入/复核/发布耗时已变为 `stale`。`fresh` 表示检查时年龄 ≤1000 ms；`stale` 表示超过该值；`unknown` 表示无可用年龄。过期或未知画面可用于历史存档，但不能直接作为已确认的当前状态驱动操作。当前生产 WGC 路径会拒绝无时间戳或过期帧；归档仍可能因编码耗时变 stale。

metadata 使用 schema 2。`source_frame.time` 是 WGC `SystemRelativeTime` 的 QPC 100 ns 计数，以十进制字符串保存，避免 JSON 浮点数精度损失。窗口身份不可完整验证时，路径/创建时间留为 `null` 并记录警告；若复核中身份从 verified 降为 limited，则拒绝继续。程序不会自动提权。性能字段包括 PNG 编码时间、归档检查耗时、PNG 字节数，以及父/工作进程各自记录的 working-set 峰值；它们不是 GPU 内存，也不能相加后代表截图相关进程总峰值。

详细行为、限制、metadata 字段及尚待实机验证项目见 [截图设计](docs/capture.md)；第三方来源与许可证说明见 [第三方说明](docs/third-party.md)。

## 实时观测

```powershell
.\build\x64\Release\stronghold-capture.exe observe --output .\captures\observe --maa-root <可信 MAA 安装绝对路径>
```

每秒采集一张游戏画面，识别后持续输出当前局面，每行一个 JSON。按 Ctrl+C 停止。截图和状态记录保存在输出目录下的会话目录中，可以用 `replay-states` 重放。命令不发送任何游戏输入。一局约 30 分钟，截图约占 7 GB。

命令尚未在真实游戏上运行。事件格式、失败处理和限制见 [实时观测](docs/live-observation.md)。

## 离线存档检查

`build\x64\Release\stronghold-capture.exe inspect-archive --archive <存档目录>` 只读检查 schema 2 的 `metadata.json` 与 RGB8 `raw.png`，输出记录标识、尺寸和原始来源元数据。此检查命令不运行分类或字段识别；分析使用 analyze-archive。离线记录一律为 `historical`；元数据中的 `fresh` 仅代表原存档写入时的检查，不表示当前画面。

C++ 调用入口为 `stronghold::load_capture_archive`，见 `include/stronghold/recognition.hpp`。局部编译与合成存档检查：`pwsh -File scripts/build.ps1 -TestRecognition`（不会运行 capture worker suite）。格式限制、错误码与验证范围见 [离线存档读取](docs/archive-reader.md)。加 `--frame <n>` 时，`--archive` 指解压后的 arkocr 录制器数据包目录，读取其中第 n 帧 JPEG，见 [录制器数据包输入](docs/arkocr-input.md)。

## 离线画面分析（有限支持）

`build\x64\Release\stronghold-capture.exe analyze-archive --archive <存档目录> --maa-root <可信 MAA 安装绝对路径>` 使用本地 MAA PaddleOCR 神经模型与 ONNX Runtime，读取兼容原图并输出画面类别、文字证据、原始来源及模型/字典指纹。分析按实测的游戏布局规则（缩放取 min(宽/1920, 高/1080)，控件左/中/右与上/中/下停靠）读取各区域，支持宽高比 4:3 到 2558×1343、UI 缩放不低于 0.75 的画面（如 3840×2160、2560×1440、2048×1080、1920×1200、1920×1080、1600×900、1440×1080），要求游戏内「UI缩放设置」为 100、使用默认界面皮肤，见 [录制器数据包输入与参考布局](docs/arkocr-input.md)。当前支持主菜单、难度页、普通休整/战斗/战后等待，以及盟约详情浮层和角色技能浮层（special_in_game，special_view 为 covenant_overlay/role_skill_overlay）。普通局内读取回合、资金、阶段和剩余时间。完整信息页和作战结果层返回 unknown，加载分类尚不支持；证据不足画面返回 unknown。所有离线结果保持 historical。分析进程会把自身降为低于正常优先级，批量并发时前台程序仍可优先获得 CPU。具体范围、保守映射、错误边界和开发 TDD 记录见 [画面分析](docs/screen-analysis.md)。

运行时和模型来自显式指定的可信本地安装，项目不重新分发这些文件。局部检查仍为 `pwsh -File scripts/build.ps1 -TestRecognition`；真实开发正例通过文档列出的环境变量显式选入，默认不读取真实 captures。独立样本评估使用 `scripts/evaluate-recognition.ps1`，开发与验证的用途分离，未知拒识不充当 loading 分类成功。

`scripts/recognition-regression.ps1` 检查识别器的输出是否逐字节不变，用于不应改变行为的重构。基准不放进仓库，因为输出包含本地存档路径和私有样本的识别结果。在 PowerShell 7 会话中运行：

```powershell
# 记录基准。目标目录已存在时拒绝写入。
& ./scripts/recognition-regression.ps1 -Record -Baseline <基准目录> -MaaRoot <MAA目录> `
    -DatasetDirectory <数据集目录1>, <数据集目录2>
# 用当前构建重跑基准中的每个存档并比较。
& ./scripts/recognition-regression.ps1 -Compare -Baseline <基准目录> -MaaRoot <MAA目录> [-Report <报告.json>]
```

比较以退出码和 stdout 字节为准。全部一致时返回 0；有变化时返回 1，并逐个列出变化样本及其顶层字段；参数或环境错误，或基线输出的 SHA-256 与记录不符时返回 2。`-DatasetDirectory` 是数组参数，`pwsh -File` 无法传入多个值，所以要在 pwsh 会话中用 `&` 调用。

用录制器开发数据包检验和改进识别器时，使用 `scripts/package_dev.py`。它有四个子命令：`analyze`（全量识别与状态重放）、`sheets`（缩略图）、`score`（与逐帧标签比对）、`regress`（新旧两个 exe 的差异）。读取数据包前，脚本先按本地的开发/验收登记做检查，拒绝未登记的包，也拒绝在开发用途下读取验收包。步骤见项目技能 `.claude/skills/package-dev-run/SKILL.md`。

整体识别验收（#1）尚未通过。最近一次冻结评分（识别器 v10，2026-12-07，两个未参与调参的录制器数据包）中，被接受为普通局内的画面，回合、资金和剩余时间没有误读；画面分类误判 3 帧，其中两帧地形说明浮层被接受为普通战斗，一帧淡出过渡被判为局外。见[验证记录](docs/arkocr-input.md#验证记录2026-12-07)。更早的 v7 独立评估见[该报告](docs/ticket02-isolated-v7-validation-20261116.md)。分类成功不代表字段正确，阶段、时间和资金不会以旧值补齐。

历史状态持久化与重新读取见 [docs/state-records.md](docs/state-records.md)。`analyze-archive` 加 `--state-output <目录>` 保存 schema 3 状态记录；schema 1 和 2 的旧记录不再读取。

`build\x64\Release\stronghold-capture.exe replay-states --records <状态目录>` 读取同一采集会话的状态记录，按来源时间排序后逐帧合成已确认状态，输出 JSON Lines。它用于离线评估和审计。规则见 [跨帧状态合成](docs/state-synthesis.md)。

离线分类与普通局内字段分析现已提供有限的支持范围（普通休整/战斗/战后等待、局外菜单/难度页、盟约详情浮层/角色技能浮层），参见 [核心字段识别](docs/core-field-recognition.md) 和 [历史状态记录](docs/state-records.md)。支持范围及尚未验证事项以对应文档为准。
