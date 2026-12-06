# 卫戍协议静态知识库：SQLite 与规程序列 I 全量知识快照

Status: resolved

## Problem Statement

编写代打策略脚本的模型需要自主查询干员、干员形态、盟约、特质及其关系。现有离线能力仅覆盖三个盟约和三名干员，以 JSON 快照和预设业务查询提供访问，不能满足模型使用熟悉的 SQL 自由筛选、连接和聚合完整赛季知识的需求。迁移动机是查询能力和关系契约，非 JSON 容量不足。

历史分析还需要知道自己引用了哪个知识快照。旧数据库文件被清理后，脚本应能获得明确的替代信息与差异依据，保留未受影响部分的复用机会，而不是因单个文件缺失必然整体失效。引用较旧知识并不自动意味着脚本错误或必须修改。

## Solution

从固定的 PRTS 来源材料构建规程序列 I 全量 SQLite 知识快照，每次发布独立文件，提供关系表、稳定公共查询视图及接受模型自编 SQL 的统一只读入口。保留完整规则原文、来源、覆盖范围及独立版本清单，让模型查询知识、追踪知识引用并判断版本变化。

默认选择指定赛季内本地最新且查询接口兼容的已发布快照；一次使用固定所选版本。显式请求的旧快照仍存在时继续使用；缺失或损坏时，可以明确提醒后采用同赛季兼容的新快照，并返回请求版本与实际版本。无法替代时明确报告不可用；差异缺乏证据时报告未知。

## User Stories

1. As a strategy author, I want to query knowledge using SQL, so that I can independently retrieve information needed by my script.
2. As a strategy author, I want to filter, join and aggregate public relations, so that I can explore questions beyond preset lookup commands.
3. As a researcher, I want a complete declared season dataset, so that sample-only coverage does not silently constrain analysis.
4. As a researcher, I want all covenants including special applicability rules, so that entries without ordinary member lists remain discoverable.
5. As a strategy author, I want ordinary and elite forms linked to the same operator, so that I can compare their differences correctly.
6. As a strategy author, I want a name lookup to expose both forms, so that an implicit form filter does not hide relevant traits.
7. As a maintainer, I want unique operator-form pairs and consistent identity relationships, so that duplicated or ambiguous records cannot be published.
8. As a researcher, I want covenant membership separate from traits and covenant gains, so that distinct game concepts are not conflated.
9. As a researcher, I want complete effect text alongside confirmed structured parameters, so that conditions and units remain inspectable.
10. As a researcher, I want unconfirmed fields reported as unknown, so that guessed semantics do not become authoritative data.
11. As a researcher, I want icon and avatar resource indexes, so that later consumers can locate the declared visual references.
12. As a maintainer, I want fixed source bytes, hashes and provenance, so that a published dataset can be audited and rebuilt.
13. As a maintainer, I want conflicting source records identified before publication, so that the database contains one coherent interpretation.
14. As a consumer model, I want published databases opened read-only, so that my queries cannot alter shared knowledge.
15. As a consumer model, I want to report suspected errors and keep temporary script notes, so that I can use newer evidence without mutating the database.
16. As a researcher, I want independently identified immutable publications, so that historical knowledge references remain meaningful.
17. As a consumer, I want the latest compatible local publication selected by default within my season, so that ordinary use does not require manual file selection.
18. As a script author, I want my selected snapshot fixed during use, so that a later publication does not silently change assumptions.
19. As a researcher, I want an existing explicitly requested old snapshot honored, so that a newer release does not override historical analysis.
20. As a script author, I want a missing old database replaced by a compatible newer local snapshot when possible, so that useful work can continue.
21. As a script author, I want requested and actual snapshot identities plus an explicit replacement notice, so that I can detect a changed knowledge reference.
22. As a script author, I want incompatible or cross-season replacements rejected, so that executable SQL is not mistaken for semantic compatibility.
23. As a script author, I want evidence-supported record differences and missing dependencies, so that I can judge which script portions remain reusable.
24. As a researcher, I want a lightweight manifest retained independently of a database file, so that deleting a file need not erase all comparison evidence.
25. As a script author, I want unavailable and unknown-difference outcomes distinguished from empty query results, so that missing knowledge does not appear to be a game rule.
26. As a maintainer, I want content versions separate from public SQL interface versions, so that data updates and query compatibility can evolve independently.
27. As a SQL client user, I want standard SQLite access to documented public tables and views, so that the database remains usable outside the unified reader.
28. As a researcher, I want valid databases readable when raw evidence is temporarily unavailable, so that loss of audit materials does not erase usable knowledge.
29. As a maintainer, I want invalid and interrupted builds isolated from publication, so that a failed update cannot damage usable snapshots.
30. As a researcher, I want legacy JSON archives to remain readable, so that introducing SQLite does not unnecessarily strand prior work.
31. As a maintainer, I want material modeling ambiguities surfaced with source examples and alternatives, so that the user can decide instead of accepting guessed data.
32. As a project contributor, I want this capability independent of state recognition, so that database expansion does not change SR acceptance or require game screenshots.

## Implementation Decisions

- 遵守已接受的 SQLite 知识快照 ADR，使用领域词汇表中的卫戍协议静态知识库、知识快照、知识引用、干员形态、干员盟约成员关系和干员盟约增益。静态规则不构成局面观测。
- 扩展既有独立离线知识构建与读取能力。SQLite 是新全量知识快照的查询存储；Python 导入程序可继续使用，不要求为迁移更换语言，不引入数据库服务进程。
- 首批范围为卫戍协议·规程序列 I，来源映射为 act3autochess / V3_1。固定材料的 26 个盟约、143 名干员及 242 条普通成员关系是核对基准，不是硬编码容量上限；精锐形态及其关系另行逐项核对，不能只由数量相等推断完整。
- 使用固定的 PRTS 镜像结构化赛季数据提供标识、实体与关系骨架，结合 PRTS Wiki 完整效果原文交叉核对。记录每份材料的来源标识、获取信息、可得修订及原始字节哈希，保留原始证据；不把可变 latest 地址当作不可变版本，也不将来源修订、知识版本或赛季冒充客户端构建号。
- 数据覆盖全部来源内适用盟约、干员、普通／精锐形态、成员关系、特质、特殊适用条件、完整效果原文和图标／头像资源索引。包括“绝技”等适用于精锐、没有枚举普通成员列表的规则型条目；不沿用小样本成员表结构静默跳过特殊项。
- 采用实体、形态、盟约、成员关系、特质、资源和来源的关系模型及公共查询视图，不以 ID 加整份 JSON 大字段代替关系建模。具体字段、索引和命令参数在后续设计与实现中落实，并记录公共契约。
- 允许实体 ID 作主键，同时约束同一干员的普通／精锐形态唯一；按干员名查询的公共视图同时呈现两种适用形态。显示名用于查询而非替代身份外键；保留不同来源 ID 的命名空间与适用范围，不凭名称猜测跨源或跨赛季身份等价。
- 干员盟约成员关系、干员盟约增益、形态特质、盟约激活条件分别表达。规则型适用条件不能伪装成显式枚举成员，未收录、未知、无适用记录与合法空结果须可区分。
- 来源明确、含义与单位及适用条件可确认的数值、属性、参数提供 SQL 查询能力，同时保留完整效果原文及来源关联。不能把条件性数字抽成无条件通用增益，不能猜测未知字段含义。
- 多材料构建由构建者及其模型负责消解重复和冲突，发布唯一且一致的事实集合；无法解释的冲突必须报告并阻止相关不一致快照发布，不静默覆盖。此组件不是持续吸收局内证据的竞争事实库。
- 每个已发布知识快照使用独立 SQLite 文件，发布后内容不可覆盖；修正或全量重建产生新标识。先完成构建、约束、覆盖与来源校验，再发布完整产物；失败或中断不产生可用半成品，也不破坏已有数据库、清单及默认选择。
- 轻量版本清单独立于 SQLite 文件，包含赛季、来源、查询接口版本及实体记录内容摘要。摘要比较须有可比语义，覆盖记录所表达的相关规则与关系变化，不能只比较显示名；仅在有证据时报告相同、变化、新增或缺失，不可比时明确未知。清单不负责重建已删除的原文。
- 内容版本与公共 SQL 查询接口版本分离。公共表／视图的字段及关系含义构成契约，内部重构可借视图维持兼容；语义不兼容必须显式表达，不能以查询执行成功作为兼容证明。
- 统一只读入口接受模型自编查询，支持筛选、连接及聚合，负责只读执行、快照选择、版本／来源元数据、替代提醒及请求与实际快照标识。不得提供修改已发布库的能力；写语句及通过查询入口产生数据库写入的操作必须被拒绝。
- 标准 SQLite 客户端可直接读取公共表／视图，并自行承担只读配置与版本检查；文件本身不负责发提醒或选择替代版本。提供公共模式及查询使用说明，避免要求模型阅读内部实现才能查询。
- 默认选择用户指定赛季内本地发布顺序最新且查询接口兼容的已发布快照，不按文件修改时间排序，不推断当前客户端适用。支持显式选择快照；一次分析／运行固定所选快照，后续发布不使其自动切换。
- 显式请求且仍有效的旧库继续按原版本读取。旧库缺失或损坏时，统一入口可选用本地同赛季、查询接口兼容的新快照，明确返回替代原因、请求版本与实际版本；数据库损坏时拒绝读取其内容，再按相同规则寻找替代。没有合适替代时明确不可用，不伪造空记录、默认数据或跨赛季映射。
- 版本信息、可比记录摘要和缺失项帮助模型判断局部复用。接口兼容不保证规则未变；旧引用本身也不证明脚本必须修改。任意脚本的依赖识别、部分失败处理及改写由脚本作者负责，数据库不承诺自动理解脚本或保证其正确性。
- 构建阶段校验来源、覆盖及关系；读取入口打开库时校验文件完整性和接口元数据，不在每条 SQL 执行前重新解析 HTML。原始材料缺失而数据库有效时仍允许查询，明确提示原始证据当前不可复核；不能把原始材料缺失与数据库损坏混为一谈。
- 模型默认只读数据库；发现疑似错误须报告用户，可查 PRTS 或对局证据，并在自身脚本或备注内临时使用修正信息，不回写数据库。通常参考“局内 > 现查 PRTS > 已有数据库”，但不强制消费者采用该排序，不触发自动更新。
- 保留旧 JSON 只读查询能力；新 SQLite 产物与旧来源建立关联并使用不同快照标识。用户允许现有三盟约／三干员测试用数据被全量数据替代，无需为这些测试数据永久保留副本；此授权不涵盖删除原始证据或任意正式历史归档。
- 若实现中出现影响数据含义、关系或兼容判断的模糊结构，提交具体源材料例子、建模选项与推荐方案请用户决定；继续不依赖该决定的工作，不以猜测填充正式数据。

## Testing Decisions

- 用户已确认主要测试边界为既有离线 CLI：“固定 PRTS 材料 → 构建完整 SQLite 知识快照 → 通过统一只读入口执行自编 SQL”。辅以标准 SQLite 连接核验同一产物的公共表／视图与直接查询能力。无需新增面向内部解析器或私有存储类的测试边界。
- 复用既有知识 CLI 测试的子进程、临时目录、固定输入、结构化结果及失败退出码风格；已有 prior art 包括指定版本查询、确定性重建、重复身份拒绝、成员关系冲突、损坏快照、并发发布和中断构建隔离。测试断言外部行为及公共 SQL 语义，不锁定内部表组织、函数调用次数或私有实现。
- 对固定真实材料做独立覆盖清点和来源抽查，验证全量盟约、干员、形态、成员关系、特质、效果原文、资源索引与来源关联；专门检查“绝技”、普通／精锐特质差异及来源 ID 关联。期望来自固定材料及独立核对记录，不能仅从构建器输出反推。
- 用实际 SQL 验证按名称同时检索两种形态、成员／特质连接、筛选和聚合，以及原文、条件、单位及未知值语义。验证唯一约束与关系完整性，重复形态、断裂引用、未解释冲突和缺失必要结构不能发布为完整库。
- 验证统一入口拒绝数据和模式写入，查询后已发布产物保持不变；标准客户端可读取公共契约。验证原始材料移走后有效库仍可查询且审计不可用可见；损坏库不可被当作有效库读取。
- 用两个内容可区分的本地发布验证默认最新选择、显式旧版保持、使用中固定版本、同赛季兼容替代及请求／实际标识。改变文件修改时间不得改变发布顺序；跨赛季与接口语义不兼容的库不得作为替代。
- 验证保留旧清单但删除旧库时，可以报告有证据的记录差异；覆盖变更、移除及关系或特质变化。旧清单缺失或摘要不可比时报告差异未知，不误报未变；无可用替代与正常空查询结果分别表达。
- 验证重复构建的规范化业务内容一致；不要求包含运行元数据的 SQLite 文件逐字节相同。用新增、修改、移除和异常输入验证重建不混入旧记录、已有发布不变、失败不影响默认可用版本；并发或中断发布不能暴露半成品。
- 保留旧 JSON 读取回归。小样本合成材料用于可控异常及版本场景，不以合成数据宣称真实赛季覆盖或游戏规则正确。
- 验收记录须分别列出已通过检查、未验证事项与实际来源范围。本规格不需要真实游戏截图，不运行 SR 或模型识别测试，不据数据库完整性推断识别准确率、当前客户端适用性或策略有效性。

## Out of Scope

- 接入或修改 SR、OCR、截图、Analysis、StateRecord、状态持久化和策略执行；不改变 SR ticket 02 或其他既有票的验收。
- 游戏输入、真实对局验证、规则公式执行器、自然语言规则解释执行、阵容收益计算或任意旧脚本自动拆分及修复。
- 运行期间自动收集新证据、在线回写、竞争事实存储、强制可信度排序、定时抓取、无人值守更新及自动联网发布。
- 跨赛季自动身份映射或自动替代、客户端版本检测、全部赛季历史覆盖、来源官方完整性认证。
- 图标／头像媒体批量下载、真实游戏图像匹配及完整历史网页依赖复原。
- 任意正式历史归档或原始来源证据的删除、全局配置修改及远端推送或数据分发。

## Further Notes

架构依据：[SQLite 知识快照 ADR](../../docs/adr/0001-sqlite-knowledge-snapshots.md)；术语依据：[领域词汇表](../../GLOSSARY.md)。本规格承接已完成的[小样本静态知识规格](../static-knowledge/spec.md)，不重开原有已完成议题。

用户已确认测试边界并发布六个实现议题，随后授权在 `.worktrees/static-knowledge-integration` 实现。依赖关系为 01→02→03，以及 01→04→05→06。实现使用集成分支 `codex/static-knowledge-sqlite`，遵守票中的不自动提交要求；原始材料和正式历史归档不删除、不对外分发。

来源和覆盖研究是构建输入与核对依据，不等同于已实现 SQLite 模式或已通过全量验收。实现时记录所用固定来源的具体标识、哈希、覆盖清单及检查结果；继续保留署名和来源说明，不把本地构建授权扩展为原文、原始材料或派生数据库的对外分发授权。

## Answer

六票已在 `codex/static-knowledge-sqlite` 工作区实现并通过约定的离线检查，未创建 commit 或推送。入口 `scripts/knowledge.py` 新增 `sqlite-build`、`sql`、`select`、`compare`，旧 JSON 查询继续保留。公共 SQL 接口为 1、可比摘要为 v2；独立清单、兼容替代、固定引用和差异未知语义均有 CLI 验证。

最终 74/74 项测试、14 文件编译检查及新增文件差异检查通过；真实完整快照 full-07/full-08 独立逐项核对通过，26 盟约、143 干员、286 形态、484 成员边、329 引用特质和 169 资源索引的规范化内容一致。双轴审查及集中修复复核无剩余发现。使用说明见[公共入口](../../docs/static-knowledge-sqlite.md)，具体证据和限制见[集成验证记录](../../docs/static-knowledge-sqlite-review.md)。固定来源核验不代表当前客户端、对局、SR 或图像匹配验收。
