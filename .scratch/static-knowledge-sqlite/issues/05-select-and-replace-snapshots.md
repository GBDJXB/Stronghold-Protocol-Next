# 05: 默认版本选择与缺失／损坏旧库替代

**What to build:** 用户通过统一只读入口选择指定赛季的本地最新兼容知识，或继续读取明确指定的旧版；旧文件缺失或损坏时，在明确提醒和版本标识下使用合适替代，无法替代则得到清晰的不可用结果。

**Blocked by:** 04：历史快照重建、独立清单与失败隔离。

**Status:** resolved

**当前接手位置：** 从仓库根目录进入 `.worktrees/static-knowledge-integration`，使用 `codex/static-knowledge-sqlite` 分支（Git 基线 `5b0f833`）。本票已集成，最终实现包含该工作树中尚未提交的文件；下文「等待按文件合并」是历史记录，无需从旧票据分支恢复或再次合并。

- [x] 未显式指定快照时，在指定赛季内按本地发布顺序选择最新且公共查询接口兼容的有效快照；改变文件修改时间不能改变选择，不推断当前客户端适用。
- [x] 显式请求且仍有效的旧快照继续被使用，即使存在更新版本。一次分析／运行固定实际所选快照，新发布不使其隐式切换，提供消费者可复用的明确选择结果。
- [x] 显式旧库缺失或损坏时，可寻找本地同赛季、公共查询接口兼容的新快照；损坏内容不能先作为有效知识被查询。
- [x] 替代结果明确包含原请求与实际快照标识、替代原因及提醒；兼容仅指查询契约，不能声称规则内容未变。旧库存在且有效时不能以替代为由改用新版。
- [x] 没有合适替代时明确不可用；不伪造空记录、默认事实，不跨赛季替代，不以 SQL 能执行证明语义兼容。缺少判断所必需的版本信息时不能猜测兼容。
- [x] 默认最新选择及替代只考虑完整已发布产物，遵守 ticket 04 的完整性和失败隔离；标准 SQLite 客户端直接访问不被宣称具有自动提醒或替代能力。
- [x] 通过 CLI 与自编 SQL 验证默认选择、显式旧版、固定版本、文件缺失、损坏、无可替代、不兼容及跨赛季情况，结果可与正常空查询区分。
- [x] 使用小型可区分发布即可独立验收，不依赖全量内容或脚本自动分析；说明替代后的脚本正确性和复用范围仍由作者判断。


## Answer

实现于 `codex/sqlite-ticket05` 工作树，等待按文件合并；未创建 commit。`select` 与 `sql` 共用赛季／序列／接口兼容和发布顺序选择；有效显式旧库保持，缺失或损坏时必须由保留清单证明原上下文及发布顺序，仅采用严格更新的有效兼容正式库。返回请求与实际标识、选择原因和替代警告；不可用与正常空查询分开。缺失必要旧清单信息时不猜测。

成功选择结果包含固定引用（ID、数据库 SHA256、赛季、序列、接口版本）；保存后通过 `sql --selection FILE` 复用。后续发布不切换引用，固定库消失、损坏、哈希或上下文不符时返回 `pinned_unavailable`，不隐式替代。标准 SQLite 客户端自行承担这些检查。公共 `operator_forms` 视图存在性、列与零行准备校验一并补齐，畸形清单按无效候选跳过。

文档：`docs/sqlite-knowledge-selection.md`，生命周期文档已交叉引用。公共上下文管理器 `open_selected_snapshot(...)` 返回 `(opened, selection_result)`，供后续差异票复用。当前 effort 不存在 map.md，因此未新增未经要求的 map。

检查证据：

- `python scripts/test_knowledge_sqlite_selection.py`：9/9，通过 CLI 验证 mtime 不影响发布顺序、显式旧版、可区分规则版本、固定引用、缺失／损坏替代、无替代、跨赛季／序列／接口、严格更新限制、pending／损坏隔离、缺失必要清单元数据、畸形候选和公共视图缺失。
- `python scripts/test_knowledge_sqlite.py`：6/6。
- `python scripts/test_knowledge_sqlite_operators.py`：6/6。
- `python scripts/test_knowledge_sqlite_history.py`：8/8。
- `python -m py_compile scripts/knowledge.py scripts/knowledge_sqlite.py scripts/knowledge_sqlite_selection.py scripts/test_knowledge_sqlite_selection.py`：通过。

TDD 逐片执行并观察失败后实现：select 命令缺失、固定引用参数缺失、缺失／损坏库无法替代、不可用字段缺失、公共视图缺失仍成功、深层畸形清单中断选择；对应行为均已转绿。兼容排除与缺失清单矩阵补充验证已有选择约束。

范围：合成固定输入的知识生命周期，不证明全量覆盖、当前客户端适用或策略正确性；未运行旧 JSON 26 项（由集成统一回归）、SR、真实截图或游戏输入。消费者仍须判断替代后规则差异及脚本复用；差异报告留给 ticket06。

## Final integration

已集成到 `codex/static-knowledge-sqlite` 工作区；最终 74 项知识 CLI 检查通过，审查问题已集中修复。未提交或推送。实现 worktree 的路径属于执行历史；最终交付及验收记录见[集成审查与验证](../../../docs/static-knowledge-sqlite-review.md)。

## 追加审查修复（2026-11-17）

追加审查修复：从权威manifest读取最多64KiB元数据前缀，标准新旧清单无需读取全部记录摘要；异常或不同排列回退完整JSON，最终选择仍执行完整数据库与清单校验。无重复的选择元数据，不改写历史。验证记录见[追加审查修复报告](../../../docs/static-knowledge-sqlite-review-fixes.md)。

## Comments

### 第二轮审查修复（2026-11-17）

默认发现跳过非法目录标识，读取时独立核验接口 1 的全部公共关系及列；缺表/列或无效较新候选不会阻断有效旧候选。当前固定材料默认选择 review-fix-04，证据可用；统一门禁 102/102 通过。见[第二轮修复报告](../../../docs/static-knowledge-sqlite-review-round2.md)。
