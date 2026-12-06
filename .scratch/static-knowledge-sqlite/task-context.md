# SQLite 静态知识任务上下文

本文件记录本地任务的实际路径；移动工作区后重新核验并更新。相对路径均以工作区为根。

- 仓库主工作区：`D:\Projects\Stronghold-Protocol-Next`
- 集成工作区：`D:\Projects\Stronghold-Protocol-Next\.worktrees\static-knowledge-integration`
- 分支：`codex/static-knowledge-sqlite`
- 基线提交：`5b0f833fbdbec21b67c305c096eb78a3abc00f0e`；当前实现包含未提交内容，交付时另附逐文件哈希清单。
- Spec：[spec.md](spec.md)
- Tickets：[01](issues/01-build-and-query-covenant.md)、[02](issues/02-query-operator-forms-and-relations.md)、[03](issues/03-query-complete-sequence-knowledge.md)、[04](issues/04-rebuild-and-isolate-snapshots.md)、[05](issues/05-select-and-replace-snapshots.md)、[06](issues/06-compare-records-for-script-reuse.md)。
- 设计：[接口](../../docs/static-knowledge-sqlite.md)、[生命周期](../../docs/sqlite-knowledge-lifecycle.md)、[选择](../../docs/sqlite-knowledge-selection.md)、[完整内容](../../docs/knowledge-sqlite-complete.md)、[ADR](../../docs/adr/0001-sqlite-knowledge-snapshots.md)。
- 检查入口：[check-knowledge.ps1](../../scripts/check-knowledge.ps1)；对应 CI：[knowledge-checks.yml](../../.github/workflows/knowledge-checks.yml)；[固定来源与反例矩阵](../../docs/knowledge-validation.md)。最新修复证据：[SKI04 复审修复](../../docs/static-knowledge-sqlite-review-ski04.md)；前轮：[SKI03](../../docs/static-knowledge-sqlite-review-ski03.md)；较早记录：[SKI code-review 02](../../docs/static-knowledge-sqlite-review-ski02.md)、[第二轮审查修复](../../docs/static-knowledge-sqlite-review-round2.md)、[追加审查修复](../../docs/static-knowledge-sqlite-review-fixes.md)。
- 领域词汇：[GLOSSARY.md](../../GLOSSARY.md)。
- 当前差异：原主工作区 `.scratch/static-knowledge` 及此前引用的 `docs/agents/issue-tracker.md` 已不存在；本轮未操作议题状态或新增领域决策。固定来源副本及独立重清点在 `build/ski02/source-root`，恢复过程和来源哈希见最新修复报告。跨工作区引用每次先核对存在性，不能将历史路径视为已加载。
- 本轮边界：离线实现与检查；不提交、不推送、不运行真实游戏测试。
