# 06: 记录差异及局部复用依据

**What to build:** 旧库被替代后，用户和模型可以利用保留的版本清单获得有证据的记录变化与缺失信息，判断脚本中哪些依赖仍可复用；材料不足时明确知道差异未知，而不是被迫假设全部失效或全部不变。

**Blocked by:** 05：默认版本选择与缺失／损坏旧库替代。

**Status:** resolved

- [x] 经统一读取能力提供显式版本比较，并让替代场景可以取得请求版本与实际版本的差异依据；旧 SQLite 文件不存在但轻量清单仍在时仍可比较有充分证据的记录。
- [x] 对可比身份和摘要语义报告记录相同、变化、新增或缺失，比较涵盖原文、条件、特质及相关关系变化，不只比较显示名或实体数量。
- [x] 清单缺失、摘要版本不可比或身份无法可靠对应时，明确报告对应差异未知；不把未知标为未变，也不从摘要重建已删除原文或猜测跨赛季身份。
- [x] 缺失项信息足以让调用者对已知记录依赖做局部判断；SQL 本身合法返回空结果与版本中记录不可用分别表达，不承诺自动解析任意 SQL 或脚本以恢复全部依赖。
- [x] 差异结果保留两个知识快照的标识与比较限制。接口兼容不等于数据一致；引用旧知识不自动触发脚本必须修改的结论。
- [x] 提供按记录比较和后续查询的用户操作示例，说明脚本作者负责局部失败处理、采用未受影响部分及临时备注；不将消费者发现的错误回写数据库。
- [x] 通过 CLI 构造可区分版本验证原文、条件、关系及特质变化、移除和不变记录；验证移走旧库保留清单、清单缺失、不可比摘要及正常空查询情况，不需要全量赛季库才能验证机制。
- [x] 验证比较和替代流程保持只读、既有历史不变；记录独立来源核对与合成测试各自的证明范围，不承诺自动修复旧脚本或证明真实策略有效。


## Answer

Implemented `compare --store STORE --from-snapshot-id OLD --to-snapshot-id NEW` and automatic requested/actual comparison in replacement `select` / `sql` results. Independently retained manifests suffice after the old SQLite file is moved. Entity and primary-key relation maps distinguish same/changed/added/missing/unknown, preserve both snapshot IDs, provenance/coverage, unknown reasons and limitations. Missing or malformed evidence, incompatible schemas/interfaces/contexts and unprovable identities remain unknown; legal empty SQL remains successful rows=[]. No old text reconstruction, cross-season guessing or script rewriting.

Digest schema v2 fixes propagation of all covenant-owned applicability/clauses/parameters/resources into member form/operator summaries, carries primary-key and recursively linked namespace/scope identity proof, excludes audit source labels/DOM locators, and avoids treating NULL covenant_id as a link to all operator portraits. Existing v1 publications remain readable and differences unknown; SQL interface remains version 1. Historical publications were not rewritten.

Validation: final `python scripts/test_knowledge_sqlite_comparison.py -v` passed all 12 CLI tests (22.931s), including real source namespace transition, text/conditions/traits/relationships, add/remove/unchanged, old DB removal, absent/incomparable/malformed manifests, cross-season publications, pure provenance changes, resource propagation and unrelated-avatar isolation. The SQLite regression suite passed 46 tests (35 existing + 11 newly present when that discovery started, 81.987s); the last added avatar-isolation test passed both independently and in the final 12-test run. py_compile for all five touched Python files and git diff --check passed. Root owns the final all-suite run, independent two-axis review and real full-source v2 publication/validation. Synthetic evidence does not prove true season coverage, current-client applicability or strategy effectiveness.

Frozen 8-file source set copied byte-identically from sqlite-ticket06 into static-knowledge-integration; both HEADs verified 5b0f833fbdbec21b67c305c096eb78a3abc00f0e. Files: scripts/knowledge.py; scripts/knowledge_sqlite.py; scripts/knowledge_sqlite_selection.py; scripts/knowledge_sqlite_comparison.py; scripts/test_knowledge_sqlite_comparison.py; docs/sqlite-knowledge-comparison.md; docs/sqlite-knowledge-lifecycle.md; docs/sqlite-knowledge-selection.md. No commits, staging, pushes, original-source edits, game inputs or SR execution. Parent-reproduced unrelated malformed publication-catalog entry bug remains reserved for the single post-review fix agent.

## Final integration

已集成到 `codex/static-knowledge-sqlite` 工作区；最终 74 项知识 CLI 检查通过，审查问题已集中修复。未提交或推送。实现 worktree 的路径属于执行历史；最终交付及验收记录见[集成审查与验证](../../../docs/static-knowledge-sqlite-review.md)。
