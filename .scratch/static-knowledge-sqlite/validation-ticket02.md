# Ticket02 验证记录

## 已实现与来源范围

仅代表性局部导入；`coverage.scope=partial`，全部赛季完整性标志仍为0。公共SQL接口版本1增量扩展，内容版本2。实现文件 `scripts/knowledge_sqlite_content.py`；公共契约 `docs/knowledge-sqlite-operators.md`。

固定材料原路径：
- `D:/Projects/Stronghold-Protocol-Next/.scratch/static-knowledge/upstream/activity_table.json`，SHA256 `5a40a41e4523a3ce84cbee1b60477fff9813d954510e9c42dea192dc3b56864e`。
- `D:/Projects/Stronghold-Protocol-Next/.scratch/static-knowledge/upstream/character_table.json`，SHA256 `bf578356c458a03242eb82568b82f1e24391767990e57d25d480c465fd7d2267`。
- `D:/Projects/Stronghold-Protocol-Next/.scratch/static-knowledge/exploration/round2/record.html`，Wiki修订450448，SHA256 `5c5c0e6c6cd8e34a26b10ceb6dbc0ac85cbd70ed31e9501a11e6fc8a3322da97`。

独立源材料抽查：黑键 `char_4046_ebnhlz`，普通 `chess_char_4_01_a` 显式 `upgradeChessId=chess_char_4_01_b`。普通、精锐分别引用 `garrison_08_a/b`；各自 `bondIds` 为 `lethaniaShip,preciShip`，两个盟约的反向 `chessIdList` 均包含两形态。原文差异为每次1/2层，每回合上限8/16。对固定来源实际CLI构建及SQL查询返回两形态、各2成员关系；证据可用=true。

## 执行及结果

工作目录：`D:/Projects/Stronghold-Protocol-Next/.worktrees/sqlite-ticket02`。

1. TDD首轮：`python -B -X utf8 -m unittest discover -s scripts -p test_knowledge_sqlite_operators.py -k test_name_query`，red为公共 `operator_forms` 不存在；实现后green。
2. 增益语义red：`bond_self` 原先仅标unknown；增加明确rule_target后green。
3. 重复原JSON键red：原先静默覆盖；唯一键JSON解析后拒绝发布，green。
4. 精锐正反成员矛盾red：原先只核普通；核两形态后拒绝发布，green。
5. 显式升级来源冲突red：shop goldenChessId与upgradeChessId矛盾原先未拒绝；一致性校验后green。
6. 最终 `python -B -X utf8 -m unittest discover -s scripts -p test_knowledge_sqlite_operators.py`，6 tests passed。
7. 最终 `python -B -X utf8 -m unittest discover -s scripts -p 'test_knowledge_sqlite*.py'`，12 tests passed（ticket01基础6 + ticket02新增6，无导入类重复执行）。
8. 实际CLI构建：`python -B -X utf8 scripts/knowledge.py sqlite-build --manifest .scratch/sqlite-ticket02-validation/bundle.json --store .scratch/sqlite-ticket02-validation/store --snapshot-id sqlite-blackkey-validation`，status=built。
9. 实际自编SQL：关联 `operator_forms/form_traits/traits/form_memberships` 按形态聚合，返回黑键普通/精锐、特质garrison_08_a/b和各2盟约。标准SQLite只读连接及合法空查询由行为测试覆盖。

新增6个测试：
- test_name_query_exposes_both_forms_with_memberships_traits_and_parameters
- test_gains_keep_explicit_targets_conditions_and_unknown_numeric_semantics_separate
- test_duplicate_raw_source_identity_is_rejected_without_damaging_publication
- test_conflicting_elite_membership_is_rejected
- test_conflicting_explicit_upgrade_sources_are_rejected
- test_duplicate_forms_broken_identity_and_wiki_membership_conflict_do_not_publish

## 限制

未完成全量赛季；未声明所有模板及间接ADD_BOND效果映射已验证。黑板原始数值可SQL查询，但正规化语义/单位未核验时显式unknown/NULL；Wiki特质原文段落不凭顺序绑定普通/精锐。未运行SR、截图、OCR、游戏输入或真实对局。无提交、暂存或推送。原始材料及生成DB未合入集成目录，保留于源工作树的scratch验证目录。
