# 规程序列 I 全量静态知识 SQL 契约

公共 SQL 接口版本 **1**，内容导入版本 **8**。本扩展覆盖固定 PRTS 来源的 `act3autochess / V3_1`，以及按拆分 Wiki 布局导入的 `act3autochess / V3_1_1`（验证记录见 [SQLite 使用说明](static-knowledge-sqlite.md#v3_1_1-更新与拆分-wiki-布局2026-12-05)）。下文的固定哈希与清点数字属于 V3_1，不表示当前客户端、对局或 SR 结果。基础入口见 [SQLite 使用说明](static-knowledge-sqlite.md)，身份和形态关系见 [干员关系契约](knowledge-sqlite-operators.md)。

## 固定来源与完整声明

Bundle 使用 `coverage.scope=complete`，明确列出 `covenant_ids` 和 `operator_ids`。构建器将盟约集合与指定赛季 `bondInfoDict` 对照，将干员集合与明确升级链、shop身份、隐藏例外规则导出的来源 roster 对照，并核验 Wiki roster、枚举型盟约卡片与干员表的双向成员名单、来源枚举边的全部目标、每一普通成员关系、每一形态正反成员关系、全部引用特质及资源索引。两种形态均保留，不用数量相等推断对应关系。支持解析的 JSON 明确参数按条件、事件、对象/普通精锐、属性、单位和值与 Wiki 对照，矛盾时报告盟约 ID 并拒绝；JSON 概述未给出的层数公式不据此推断冲突。失败不发布、不改写已有快照；全部成功后才写入 `complete` 和六项完整性标志。

效果原文指可见 Wiki 规则文本；显式隐藏的术语释义不进入 `effect_source_text` 或条款，完整 HTML 仍按原始字节保存在来源证据中。

完整构建也对照 Wiki 的全部盟约卡，额外或重复卡片不能被选定 JSON 集合掩盖。来源枚举成员边必须全部落在实际导入形态中；未归属干员的形态即使两侧引用一致，也不能静默丢弃后声明完整。规则型精锐适用条目与枚举成员列表相矛盾时拒绝发布。

参数一致性核对区分触发对象与效果对象、普通/精锐、事件、局部条件及概率/伤害倍率等语义角色；分号和句号切断前一独立规则的条件继承。这里只确认支持的明确词法，不承诺理解任意自然语言。公开百分比 `attribute` 仍为原文前缀；内部语义角色不替换其既有含义。

多触发条件保存有序的事件、并列对象及明确且/或连接；带类型的造成／受到／承受伤害事件也进入事件签名。百分比允许数值与 `%` 之间有空白。伤害类型从同一效果局部提取，施受方向只取自触发短语之后的效果部分，因此“受到伤害时反弹5000点物理伤害”仍记录为造成方向的 `physical_damage`。明确“受到/承受”的固定伤害量分别使用 `physical_damage_taken`、`arts_damage_taken`、`true_damage_taken`，单位仍为 `damage`，保留条件全文；不把受伤量当作造成伤害量。部分构建也不能以 null、对象或其他假值替代结构化成员列表。

`effect_parameters` 新增 `attack_speed_change / attack_speed`，保存明确的攻击速度或攻速变化；`physical_damage`、`arts_damage`、`true_damage` 使用 `unit=damage`，保存来源明确标注类型的固定伤害。均保留完整 `condition_source_text`；例如突袭的 50 层攻击速度 +50、阿戈尔的 5000 点物理伤害，不表示无条件通用属性，也不求值层数公式。

固定来源使用原始字节及 SHA256，而非构建时重新请求 `latest`。来源修订和客户端版本分别记录；本材料的 `client_build=NULL`。镜像 JSON 修订使用抓取元数据中的 ETag；Wiki修订450448，依赖修订未知。来源地址、日期精度、署名及限制保留在 `sources` / `source_limitations` 中；来源表和全部实体关联表支持审计。

| 原始材料 | SHA256 |
| --- | --- |
| activity_table.json | `5a40a41e4523a3ce84cbee1b60477fff9813d954510e9c42dea192dc3b56864e` |
| character_table.json | `bf578356c458a03242eb82568b82f1e24391767990e57d25d480c465fd7d2267` |
| char_patch_table.json | `f2f0d1689dc30f71bc32c8335dbe647613b1d22599f4bb4e72718a44041f7ad5` |
| Wiki record.html | `5c5c0e6c6cd8e34a26b10ceb6dbc0ac85cbd70ed31e9501a11e6fc8a3322da97` |

独立清点结果：26盟约、143干员、286形态、普通／精锐各242条成员边、329个被引用特质、26图标索引、143头像索引。143对形态的特质ID列表均不同。它们是本次固定证据的核对结果，不是容量上限。独立核验读取此前从 Wiki 得到的 `coverage-inventory.json`，逐项比较所有身份、成员／特质边、原始特质参数、全部盟约JSON描述和Wiki效果全文、全部干员Wiki特质全文、所有资源URL和srcset；不从导入器输出反推期望。

## 新增公共关系与未知语义

明确的 `技力±N` 使用 `sp_change / skill_point`，`初始技力±N` 使用 `initial_sp / skill_point`；`获得一次N资金` 使用 `funds_gain / fund`，`永久±N资金` 使用 `purchase_price_change / fund`。`<每叠加N层>` 使用 `covenant_layer_interval / covenant_layer`，`<首次达到/到达N层>` 使用 `covenant_layer_threshold / covenant_layer`。这些记录保留整个效果文本作为条件上下文，不能据数值推断无条件生效或执行自然语言规则。例如不屈 +5 技力与远见 2 资金、两次 -1 资金及 10/80/150 层均可筛选。

| 关系 | 契约 |
| --- | --- |
| `covenant_applicability` | 每盟约一行；`membership_mode=enumerated/rule`，`eligible_form_state`、`rule_source_text`、`source_id`、`locator`。规则型无枚举成员不等于无人适用 |
| `covenant_effect_clauses` | `(covenant_id,clause_index)`；按原文换行保留完整 `source_text`、来源和定位，不保证每行都是独立可执行规则 |
| `effect_parameters` | `(covenant_id,clause_index,parameter_index)`；显式百分比字面值／表达式、精锐人数条件、技力回复量及层数门槛，`numeric_value`、`expression`、`unit`、`attribute`、`condition_source_text`、`semantic_status` |
| `trait_confirmed_parameters` | `(trait_id,parameter_key)`；仅原始数值与文字相互核对成功的层数／上限，含 `numeric_value`、`unit`、完整 `condition_source_text`；`semantic_status=text_and_source_confirmed` |
| `resources` | `resource_id`；`resource_kind=covenant_icon/operator_portrait`，关联 `covenant_id` 或 `operator_id`，保留 `resource_namespace`、`resource_source_id`、`url`、`srcset`、`source_id`、`locator`、`mapping_basis` |

百分比参数的 `attribute` 是紧邻数值之前的**来源原文前缀**，不是正规化游戏属性名；`expression` 保留公式文本，公式的 `numeric_value=NULL`。单位 `percent` 表示百分数点字面量，不能当0至1倍率直接执行；条件全文随每个参数保留，不能抽成无条件增益。`explicit_source_expression` 只确认来源表达式；`explicit_source_condition` 的 `attribute=eligible_elite_count`、`unit=operator` 确认该条款的精锐人数门槛。`attribute=sp_recovery, unit=skill_point` 保存明确的“回复N点技力”；`attribute=covenant_layer_threshold, unit=covenant_layer` 保存明确的“<达到N层>”门槛。回复量携带整个盟约效果作为条件上下文，以保留同句概率和跨行条件，不代表无条件回复。例如迅捷的12／15点技力及40层门槛均可查询；不推算“等概率”的数值。不实现公式或规则执行器。

`trait_confirmed_parameters` 仅确认 `bond_add_count` 与文字“层数+N”一致，或 `max_add_count_per_battle` 与“每回合／每场战斗至多叠加N层”一致。单位分别为 `covenant_layer`、`covenant_layer_per_round`、`covenant_layer_per_battle`；不能凭黑板键名把“每回合”改成“每场战斗”。黑键两形态可查1／2层、8／16层每回合上限及击倒敌人条件。其他数值未解码时仍在 `trait_parameters` 原样保存 `semantic_status=unknown, unit=NULL`，新增确认表不覆盖这些原始证据。

`traits.description`、`traits.garrison_description` 以及 `form_covenant_gains.condition_source_text` 可为 SQL NULL，表示来源没有提供该字段文本。真实例子 `garrison_169_a` 的两项描述均NULL；对应普通形态 `chess_char_5_03_a` 与 Wiki仍保留完整周围12格、回复3点技力效果。不能把形态整体描述擅自归属给某个子特质。缺少必要结构／引用仍使构建失败，不能用空字符串或猜测填补。

## 绝技与资源身份

`suntShip / 绝技` 保存 `BOARD_ALL_CHESS`、`count_threshold_upward_golden` 和原始激活参数。`membership_mode=rule, eligible_form_state=elite` 表示所有干员的精锐形态均能参与该盟约；没有伪造 `form_memberships` 行，也不表示要求全场全部干员精锐。Wiki完整原文保留2名精锐攻击力+30%、5名精锐技力消耗-30%。

头像资源使用唯一 roster 标题关联已确认的来源干员身份，URL作为不透明的Wiki资源地址保留；URL文件名不证明游戏身份或形态专用头像。医疗阿米娅是 `charId=char_002_amiya`、`tmplId=char_1037_amiya3`、`prts.char_patch_table.patchChars` 身份，Wiki roster 头像仍指向阿米娅资源。镜像前端另有 `char_1037_amiya3 → char_1037_amiya3_2` 重定向规则（已保存来源审计记录）；本构建不使用猜测拼接URL，也不把Wiki头像冒充经过验证的医疗形态游戏资产。未下载图像、未验证URL可达性或图像匹配。

## 查询与复核

```sql
SELECT f.name,f.form_state,p.parameter_key,p.numeric_value,p.unit,p.condition_source_text
FROM operator_forms f JOIN form_traits ft USING(form_id)
JOIN trait_confirmed_parameters p USING(trait_id)
WHERE f.name='黑键'
ORDER BY f.form_state,p.parameter_key;
```

```sql
SELECT c.name,a.membership_mode,a.eligible_form_state,p.attribute,
       p.numeric_value,p.expression,p.unit,p.condition_source_text
FROM covenants c JOIN covenant_applicability a USING(covenant_id)
JOIN effect_parameters p USING(covenant_id)
WHERE c.covenant_id='suntShip'
ORDER BY p.clause_index,p.parameter_index;
```

```sql
SELECT f.form_state,COUNT(*) AS membership_edges
FROM operator_forms f JOIN form_memberships m USING(form_id)
GROUP BY f.form_state;
```

本地构建清单和验证报告位于忽略目录 `build/sqlite-complete/`，仅本地研究，未授权对外分发原文、原始材料或派生数据库。保留 `prepare.py`（固定来源清单生成，不联网）、`bundle.json`、`validation.json` 和不可覆盖的两次完整发布。通用独立核验脚本可追踪：

```powershell
python -X utf8 build/sqlite-complete/prepare.py
python -X utf8 scripts/knowledge.py sqlite-build --manifest build/sqlite-complete/bundle.json --store build/sqlite-complete/store --snapshot-id review-fix-01
python -X utf8 scripts/knowledge.py sqlite-build --manifest build/sqlite-complete/bundle.json --store build/sqlite-complete/store --snapshot-id review-fix-02
python -X utf8 scripts/validate_knowledge_sqlite_complete.py --source-root D:/Projects/Stronghold-Protocol-Next/.scratch/static-knowledge --database build/sqlite-complete/store/review-fix-01/knowledge.sqlite3 --compare build/sqlite-complete/store/review-fix-02/knowledge.sqlite3 --output build/sqlite-complete/review-fix-validation-02.json
python -m unittest discover -s scripts -p 'test_knowledge_sqlite*.py' -v
```

已存在的发布ID应继续只读；重做构建使用新ID。两次构建比较规范化业务表内容（排除快照运行身份），不要求SQLite字节相等。独立核验脚本依赖断言，入口明确拒绝 `python -O` 或 `PYTHONOPTIMIZE` 导致的优化模式，避免跳过检查后误报通过。公开CLI与标准SQLite连接均已用于过滤、连接、聚合和原文查询。缺失来源证据与损坏数据库的生命周期语义不变。

内容导入解析全量JSON／DOM，内存随来源及关系数量增长；当前逐实体定位DOM，时间约为 `O((B+O)H + FB + P)`，空间 `O(H+J+P)`（盟约B、干员O、形态F、HTML节点H、JSON大小J、参数／关系P），适合本地离线批处理，未承诺在线低延迟。未验证当前客户端适用、官方完整性、全部黑板键语义、图像可用性或SR准确率；没有截图、OCR、游戏输入或真实对局操作。


SKI04 语义检查保留单个触发事件内并列对象及连接词，区分百分号前空白、伤害类型、伤害增减方向与带类型的伤害触发。触发条件中的“受到伤害时”不再决定后续反弹效果的伤害方向。名册必须位于“干员数据库”章节，直接表头完整匹配“预设/原型干员、盟约、特质”；独立审计分别从固定归档结构和来源身份建立行索引，拒绝同名解释表及缺失名册。
