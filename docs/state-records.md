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

特殊视角只接受 `covenant_overlay` 和 `role_skill_overlay`。旧的 `information` 和 `result` 返回 `state_invalid`。未知来源类型、字段校验失败或来源关联不一致也返回 `state_invalid`。Schema 1 和 2 返回 `state_version`。

记录输入须为普通文件且不能是 reparse point。JSON 上限 2 MiB，内嵌元数据上限 1 MiB。保存与重读的时间和额外空间均为 O(记录字节数)。
