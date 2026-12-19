# 历史状态记录

## 使用

```powershell
./build/x64/Release/stronghold-capture.exe analyze-archive --archive <兼容截图目录> --maa-root <可信MAA目录> --state-output <状态目录>
./build/x64/Release/stronghold-capture.exe analyze-archive --archive <arkocr数据包目录> --frame 1 --maa-root <可信MAA目录> --state-output <状态目录>
./build/x64/Release/stronghold-capture.exe inspect-state --record <状态记录文件>
```

`--state-output` 为可选参数。每次保存生成独立的 UUID JSON，先写同目录临时文件并 flush，再无覆盖发布。写入失败返回 `state_io`。

## Schema 3

`save_state_record` 返回文件路径，`load_state_record` 返回不含像素的历史 `StateRecord`，`inspect-state` 输出同一 schema。记录包含创建时的 UTC 时间 `saved_at`、画面分类及原因、证据、识别器和运行时版本、分类模型与字典 SHA256。所有记录的 `observation_status` 均为 `historical`。

`source.kind` 定义来源类型。两类来源都保存绝对路径和作为字符串嵌入的 `metadata_json`，重读时仅校验记录及其内嵌元数据，因此原始目录移动后仍可查看历史结果。

| 来源 | 字段及校验 |
| --- | --- |
| `wgc_record` | `frame_id`、`directory`、`request_start`、`request_end`。帧 ID 和请求起止时间须与 WGC schema 2 元数据一致，同时检查 `raw.png` 路径、QPC 时钟与单位、窗口身份。请求时间是 UTC 墙钟时间，源帧 QPC 时间保留在元数据内。 |
| `package_frame` | `package_id`、`frame_index`、`captured_at`、`source_time_100ns`、`package_directory`。校验包 ID 格式、帧序号 1–999999、UTC 时间和十进制字符串形式的源时间，并比对 `arkocr-package/2` 或 `/3` 元数据内的包 ID、两处帧索引、帧的 `captured_at_utc` 和源时间；`source_format` 须与内嵌 manifest 的 `schema` 一致。 |

`round`、`funds`、`stage` 和 `remaining_time` 各自保存 `status`、`value`、`confidence`、`reason`、`raw_text`、模型与字典 SHA256。普通局内才能保存 `recognized`，且需要值、字段模型来源和运行时版本。记录接受的回合为 1–99 的整数，资金为非负整数，阶段为 `rest`、`combat` 或 `waiting`，剩余时间为 0–999 秒。状态 `unknown` 的值为 JSON `null`。

`covenant_bar` 保存 HUD 盟约栏的单帧观测，判定规则见[划动工具](swipe-tool.md#hud-盟约栏的视图位置与划动转移)。字段如下：

| 字段 | 内容 |
| --- | --- |
| `alignment` | `left_aligned`、`right_aligned`、`between`、`fits` 或 `null` |
| `reason` | `recognized`、`screen_not_supported`、`unsupported_layout`、`no_rings`、`lattice_mismatch`、`partial_ring_mismatch`（相邻格点无法形成部分圆环）、`missing_lattice_ring` 或 `unaligned_end` |
| `lattice_x` | 拟合的首个完整圆环中心，1920×1080 基准像素；无完整圆环、格点拟合失败或未检测时为 `null` |
| `rings` | 升序的完整圆环中心 `full_centers`，以及两侧是否有部分圆环 `partial_left`、`partial_right` |

`alignment` 非空当且仅当 `reason` 为 `recognized`，此时 `lattice_x` 必须有值。检测只在普通局内且不宽于 16:9 时运行，其他类别只接受 `screen_not_supported`。`screen_not_supported`、`unsupported_layout` 和 `no_rings` 不得带圆环中心或 `lattice_x`，前两者也不得带部分圆环。数值按最短往返形式写出，重读后逐位相同。识别器 v12 之前保存的记录没有该字段，重读时按 `screen_not_supported` 处理。

`covenant_layers` 是数组，按从左到右的顺序对应 `covenant_bar.rings.full_centers` 的每一项：

| 字段 | 内容 |
| --- | --- |
| `center` | 圆环中心，与 `full_centers` 中的值相同 |
| `name`、`name_confidence` | 圆环下方名称的原始读数和置信度 |
| `layers` | 永久层数；没有读出时为 `null` |
| `layers_with_temporary` | 橘黄色数字表示的永久与临时层数之和；只在读出时写入 |
| `count_text`、`count_confidence` | 数字的原始读数和置信度 |
| `reason` | `count_digits`、`temporary_digits`、`unreadable_name`、`no_count` 或 `unreadable_count` |

`layers` 非空当且仅当 `reason` 为 `count_digits`，`layers_with_temporary` 存在当且仅当 `reason` 为 `temporary_digits`。两者最多一个有值，有值时必须在 0–999 内并与 `count_text` 一致。识别器 v20 之前的记录没有 `layers_with_temporary`，写回时字节不变；v19 的 `temporary_count_not_supported` 已删除，带这个原因的记录读入时拒绝。名称使用画面分类的通用模型，数字使用与 `round` 相同的字符模型，因此不重复保存模型 SHA256。识别器 v17 之前保存的记录没有该字段，重读时为空数组；字段存在时，项数必须等于圆环数。

`damage_share` 是数组，按面板从上到下的顺序记录首领战输出占比面板的每一行，最多三行。只有普通局内画面可以带这个字段：

| 字段 | 内容 |
| --- | --- |
| `percent` | 该行的输出占比，0–100；没有读出时为 `null` |
| `text`、`confidence` | 数字的原始读数和置信度 |
| `reason` | `percent_digits` 或 `unreadable_percent` |

`percent` 非空当且仅当 `reason` 为 `percent_digits`，此时它必须与 `text` 一致。数字使用与 `round` 相同的字符模型。没有行时省略整个键，空数组返回 `state_invalid`。识别器 v19 之前保存的记录没有该字段，读回时为空表，写回时字节不变。

特殊视角只接受 `covenant_overlay` 和 `role_skill_overlay`。旧的 `information` 和 `result` 返回 `state_invalid`。未知来源类型、字段校验失败或来源关联不一致也返回 `state_invalid`。Schema 1 和 2 返回 `state_version`。

记录输入须为普通文件且不能是 reparse point。JSON 上限 2 MiB，内嵌元数据上限 1 MiB。保存与重读的时间和额外空间均为 O(记录字节数)。
