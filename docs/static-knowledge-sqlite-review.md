# SQLite 静态知识：集成审查与验证

基线为 `5b0f833fbdbec21b67c305c096eb78a3abc00f0e`。按票中的不自动提交要求，审查对象是集成 worktree 的工作区差异及新增文件，而非新 commit；未推送。

## Standards

独立审查未发现 AGENTS.md / CLAUDE.md 的硬性违规。

1. P3、判断性 `possible Duplicated Code`：摘要生成器和验证器重复维护身份字段、实体／引用映射和命名空间推导。建议共享确定性契约，保留独立验证流程。
2. 额外 P2 正确性问题：独立来源核验脚本使用 `assert`；优化模式会删除检查，却仍可能返回 `status=passed`。必须拒绝优化模式或采用不会被优化移除的检查。

## Spec

独立审查确认一项 P2：发布顺序恢复读取无效目录中的 `[]` 清单时触发 `AttributeError`，阻塞无关新快照发布；旧库仍可查询。ticket 04 要求未完成产物不得被发现为可用版本，应隔离无有效发布清单结构的目录，同时保留有效历史清单用于序号恢复。

其余已检查的六票要求未发现新的、证据充分的缺失、错误实现或范围扩张。

## 集中修复与最终检查

上述三项由同一个隔离实现代理集中修复：发布序号恢复校验对象类型、格式和目录身份；独立来源核验入口拒绝优化模式；新增中立契约模块，共享身份常量及 namespace／scope 推导，生成与验证流程仍独立。另修正新增文件的两处空白问题。

修复代理的局部检查：history 9/9、comparison 12/12 通过；新发布回归先复现 `AttributeError`，再通过；正常真实来源 audit 通过，`python -O` 明确失败且不输出 passed。独立 Standards／Spec 复核均确认无剩余可操作发现；复核为只读检查，未冒称重新执行上述测试。

初次 Standards：硬性违规 0、判断性 smell 1（P3），另有正确性风险 1（P2）；初次 Spec：1（P2）。修复复核后，两轴剩余可操作发现均为 0。

## 最终集成结果（2026-11-17）

- `python -B -X utf8 -m unittest discover -s scripts -p 'test_knowledge*.py' -v`：**74/74 通过**，197.515 秒，包含旧 JSON 26 项及 SQLite 48 项。[完整执行日志](../build/sqlite-final-tests.log)。
- 14 个相关 Python 文件的 `py_compile` 通过；19 个新增源码／文档文件的 no-index 空白检查及已有文件的 `git diff --check` 通过。检查使用命令级换行选项，未修改全局配置。
- 独立核验脚本正常模式通过；`python -O` 明确非零退出，不输出 passed。[拒绝记录](../build/sqlite-complete/optimized-audit-rejected.log)。
- 新建不可覆盖的 `full-07`、`full-08`，两次完整来源核对通过：26 盟约、143 干员、286 形态、484 成员边、329 引用特质、26 图标和 143 头像索引。[v2 全量报告](../build/sqlite-complete/validation-v2.json)。
- 两份快照规范化业务 SHA256 一致：`24f6a9cecc15c7861d56131c0a3d5ef3afc635569a2163baa33af689797ed03f`。v2 比较为 comparable，全部实体和关系状态为 same；[差异报告](../build/sqlite-complete/comparison-v2.json)。默认上下文查询选择 `full-08`，普通／精锐各返回 242 条成员关系。

源码未提交或推送，数据与来源仅保留本地。核验覆盖固定来源和软件行为，未运行真实游戏、截图、OCR/SR 或图像匹配，不认证当前客户端适用性、策略正确性或全部黑板语义。断电、文件系统故障及共享文件系统持久化未验证。

## 工作树清理

本轮创建的六个 ticket worktree 和集中修复 worktree 均已清理；原有主工作树与集成 worktree 保留。清理前将全部内容归档，逐文件 SHA256、ZIP 完整性及当前文件一致性均核验通过；[归档核对清单](../build/worktree-backups/verification.json)，ZIP 与逐文件清单位于同目录。原始来源和集成目录内的全部历史快照均保留。

## 追加独立审查

后续独立审查发现5项问题，先前“无剩余发现”仅代表当时审查结论。对应修复和本轮验证见[追加审查修复记录](static-knowledge-sqlite-review-fixes.md)。
