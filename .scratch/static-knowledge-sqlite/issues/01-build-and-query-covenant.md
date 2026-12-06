# 01: 单盟约构建与只读 SQL

**What to build:** 用户可以从固定 PRTS 材料构建一个明确声明小范围覆盖的 SQLite 知识快照，指定该快照执行自编 SQL，读取盟约原文、已确认条件及来源；标准 SQLite 客户端也能查询同一公共契约。

**Blocked by:** None（can start immediately）。

**Status:** resolved

- [x] 遵守父规格及 SQLite 知识快照 ADR，以一个有固定来源依据的盟约打通离线构建、发布和指定快照 SQL 查询。中间阶段明确标记局部覆盖，不宣称完整赛季。
- [x] 使用真实关系字段及公共表／视图表达盟约、完整效果原文、可确认的激活条件和来源关联；不以整份 JSON 字段代替关系模型，不猜测未知数值、单位或条件。
- [x] 记录快照标识、赛季／序列、来源及原始字节哈希、独立的内容与公共 SQL 接口版本；来源修订不冒充客户端构建。保留来源证据及署名。
- [x] 统一入口接受自编筛选、聚合等只读 SQL，返回可辨识的快照与来源元数据；标准 SQLite 连接能读取相同公共契约，提供查询使用说明。
- [x] 统一入口拒绝数据写入、模式修改及其他通过查询导致数据库写入的操作；验证查询后发布产物未改变。标准客户端直接访问时自行承担只读配置及版本检查。
- [x] 对非法 SQL、缺失快照、不支持接口及正常空结果给出可区分结果。最初发布即不覆盖已发布快照，来源哈希错误或缺失必要结构不能暴露可用半成品。
- [x] 保留既有 JSON 只读查询与候选能力，不冒用旧快照标识；SQLite 与 JSON 共存，不要求重写导入语言或引入数据库服务。
- [x] 通过离线 CLI 子进程和标准 SQLite 连接验证上述行为；真实来源期望独立核对，合成异常材料只证明拒绝路径。必要的局部整理在引入新行为前完成，既有行为保持可验证。
- [x] 不接入 SR、OCR 或游戏输入，不自动提交、推送或对外分发数据；后续结构歧义按父规格报告具体材料、选项与建议。

## Answer

Ticket01 foundation implemented in `D:/Projects/Stronghold-Protocol-Next/.worktrees/sqlite-ticket01` without staging/commits. New `sqlite-build` and explicit `sql` CLI share relational contract with standard SQLite clients; legacy JSON dispatch preserved. Public source/effect/condition relations, independent content/interface versions, declared partial coverage, raw hashes and attribution, immutable directory publication, read-only authorizer and integrity checks implemented.

6 SQLite CLI/public SQL tests passed; 26 legacy JSON CLI tests passed. Mutation matrix rejected and published bytes unchanged; normal empty, missing snapshot, interface unsupported, invalid SQL and database damage distinct; invalid build leaves no partial publication. Real fixed `yanShip/炎` independently verified for full Wiki effect, activation3, source condition and two-source provenance. Not claiming full-season completeness.

Transferable files: `scripts/knowledge.py`, `scripts/knowledge_sqlite.py`, `scripts/knowledge_sqlite_content.py`, `scripts/test_knowledge_sqlite.py`, `docs/static-knowledge-sqlite.md`. Detailed acceptance evidence and local bundle: `D:/Projects/Stronghold-Protocol-Next/.worktrees/sqlite-ticket01/.scratch/sqlite-ticket01-validation/validation.md` and `bundle.json`. No game/SR tests or external publication. Parent integration is still required; resolved here records implementation/verification, not user acceptance of all six tickets.

## Final integration

已集成到 `codex/static-knowledge-sqlite` 工作区；最终 74 项知识 CLI 检查通过，审查问题已集中修复。未提交或推送。实现 worktree 的路径属于执行历史；最终交付及验收记录见[集成审查与验证](../../../docs/static-knowledge-sqlite-review.md)。
