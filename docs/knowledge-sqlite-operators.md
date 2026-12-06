# 干员形态及关系 SQL 契约

本契约为公共 SQL 接口版本 **1** 的增量扩展，内容导入版本 **2**。适用于指定赛季／序列的静态知识，不表示当前对局成员、盟约激活或增益生效。入口和只读约束见 [SQLite 使用说明](static-knowledge-sqlite.md)。

## 输入与覆盖

固定来源 bundle 的 `coverage.operator_ids` 可选，使用 `charShopChessDatas` 中 `tmplId || charId` 的原始身份值，不使用显示名或 chess ID。普通形态须在该身份下唯一，精锐只通过 `upgradeChessId` 连接；若 shop 同时提供 `goldenChessId`，两者须一致。来源标识保留命名空间和 `season/sequence` 范围，不声明跨赛季或不同模板身份等价。

有干员时需要一份 `character_json`，模板干员还需要一份 `char_patch_json`。来源哈希、URL、修订及署名沿用固定来源 bundle。所有收录形态的成员和显式增益目标必须同时位于 `coverage.covenant_ids`。ticket02 仍为 `partial`，各完整性标志为0，不能把局部成员关系当作赛季全量。

## 公共关系

| 关系 | 主键及语义 |
| --- | --- |
| `operators` | `operator_id`；名称、`source_character_id`、`source_template_id`、`source_namespace`、`source_scope` |
| `operator_form_records` | `form_id`（来源 chess ID）；外键 `operator_id`，`form_state=ordinary/elite`；同一干员+状态唯一，保留来源 `description` |
| `operator_forms` | 名称与形态的公共视图，包含全部两种状态，不默认过滤精锐 |
| `form_memberships` | `(form_id,covenant_id)`；显式成员关系，不包含激活状态 |
| `traits` | `trait_id`；`description`、`garrison_description`、`event_type`、`effect_type`、来源命名空间及范围 |
| `form_traits` | `(form_id,trait_id)`；`trait_index` 保留来源顺序 |
| `trait_parameters` | `(trait_id,parameter_index)`；`parameter_key`、数值 `source_value`、文本 `source_value_text`；原始黑板参数可筛选聚合，`semantic_status=unknown`、`unit=NULL`，不猜测正规化单位或无条件效果 |
| `form_covenant_gains` | `(form_id,trait_id)`；来源明确 `ADD_BOND` 的贡献／效果，保留 `target_rule`、完整 `condition_source_text`、`mapping_status` |
| `gain_targets` | `(form_id,trait_id,covenant_id)`；仅 `bond_type=bond_by_id` 且 `bond_id` 明确给出的目标；多个目标分别存行 |
| `operator_wiki_traits` | `(operator_id,segment_index)`；完整 Wiki 特质段落、类型原文、来源及定位；不凭段落顺序认定对应普通／精锐 |
| `operator_sources`、`form_sources`、`trait_sources` | 实体 ID + `source_id` + `role`；通过 `sources` 获取原文证据及哈希；`locator` 为固定材料路径 |

增益 `mapping_status=explicit_targets` 表示来源明确列出目标；`rule_target` 表示明确 `bond_self` 规则；`unknown` 表示当前未确认目标映射，包括间接 `give_garrison_id`。保留原始参数及全文，空 `gain_targets` 不等于无增益。无 `ADD_BOND` 特质的收录形态没有该类增益行；该事实与未收录干员、未知参数或合法空 SQL 结果不同。所有这些解释仍受局部覆盖限制。

## 查询示例

```sql
SELECT f.name, f.form_state, c.name AS covenant, t.description
FROM operator_forms f
JOIN form_memberships m USING(form_id)
JOIN covenants c USING(covenant_id)
JOIN form_traits ft USING(form_id)
JOIN traits t USING(trait_id)
WHERE f.name = '黑键'
ORDER BY f.form_state, c.name;
```

```sql
SELECT f.name, f.form_state, g.target_rule, g.mapping_status,
       c.name AS explicit_target, g.condition_source_text
FROM operator_forms f
JOIN form_covenant_gains g USING(form_id)
LEFT JOIN gain_targets gt USING(form_id,trait_id)
LEFT JOIN covenants c USING(covenant_id)
WHERE f.name = '黑键';
```

所有 SQL 可通过 `knowledge.py sql --store ... --snapshot-id ... --query ...` 或标准 SQLite 只读连接执行。标准客户端自行检查 `snapshot_metadata` 接口版本及 `coverage`。

## 校验与验证范围

构建拒绝重复 JSON 键、重复身份／状态、断裂升级引用、冲突的显式升级来源、重复或未收录成员目标、正反成员关系矛盾、Wiki 普通成员矛盾、断裂特质引用与重复黑板键。发布阶段异常隔离沿用快照生命周期，不改写已有发布。

固定真实材料独立抽查：`char_4046_ebnhlz` 黑键，`chess_char_4_01_a → chess_char_4_01_b`；两形态分别引用 `garrison_08_a/b`，莱塔尼亚和精准均为成员目标。原文为每击倒敌人增层1/2、每回合上限8/16。固定 Wiki 修订450448，SHA256 `5c5c0e6c6cd8e34a26b10ceb6dbc0ac85cbd70ed31e9501a11e6fc8a3322da97`；activity SHA256 `5a40a41e4523a3ce84cbee1b60477fff9813d954510e9c42dea192dc3b56864e`。代表性构建清单和产物位于 `.scratch/sqlite-ticket02-validation/`。

已验证 CLI 构建／SQL、标准 SQLite 双形态及聚合、条件与未知单位、错误拒绝和已有发布保持。尚未宣称全量赛季、所有模板、所有间接效果映射或游戏客户端适用性；不运行截图、OCR、SR或真实对局。
