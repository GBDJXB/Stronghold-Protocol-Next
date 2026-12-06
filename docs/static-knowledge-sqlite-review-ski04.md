# SQLite 静态知识 SKI04 复审修复

来源：[SKI code-review 02](codex://threads/01a2021c-be96-70e0-941f-5648ba3d33b4) 最新转交的 Standards 1–6、Spec 1–4。目标集成工作区为 `D:/Projects/Stronghold-Protocol-Next/.worktrees/static-knowledge-integration`，分支 `codex/static-knowledge-sqlite`，HEAD 保持 `5b0f833fbdbec21b67c305c096eb78a3abc00f0e`。本轮不提交、不推送，不启动游戏、截图或 OCR 测试。

## 对应结果

| 审查条目 | 修复及公开回归 |
| --- | --- |
| Standards 1 / P1 | 事件内保留并列对象、顺序和连接词，不能将“地面干员或远程干员”缩成单一远程对象；`test_parallel_trigger_objects_and_connectors_are_preserved` |
| Standards 2 / P1；Spec 1 / P1 | 接受数字与百分号之间空白；区分伤害类型、造成/受到方向、带类型的伤害触发。触发谓词不再覆盖效果方向，“受到伤害时反弹5000点物理伤害”以 physical_damage 保存；`test_spaced_damage_values_and_effect_directions_are_compared`、`test_trigger_damage_direction_does_not_override_effect_direction` |
| Standards 3 / P2；Spec 2 / P2 | 新数据库在发布时写入标识和顺序回执，再生成哈希与清单；读取校验回执。回滚后避开已占序号；缺计数器时只从连续有效历史恢复，无法确认时明确失败。超高序号不按其值分配内存。覆盖原 SKI03 恢复用例以及 SKI04 有库异常序号、缺计数器与脱离数据库清单。旧无回执库的默认排序要求计数器上界，显式及固定读取兼容；`test_legacy_order_outlier_cannot_win_but_explicit_read_remains` |
| Standards 4 / P2 | 每个效果参数必须引用实际保留的 `(covenant_id, clause_index)`；两端共同删掉条款、保留参数也为 unknown；`test_dangling_effect_parameter_without_clause_is_unknown` |
| Standards 5 / P2 | 从固定归档六张名册核准完整结构：干员数据库章节、固定表类、预设/原型干员＋盟约＋特质直接表头。导入和独立审计分别实现该规则；公开构建拒绝错误表头，独立来源关联审计也拒绝 |
| Standards 6 / 判断项 | 审计器建立一次消歧名册索引，供来源定位和特质文本核对使用；不再在两个路径重复匹配三列和首链接 |
| Spec 3 / P2 | v5 将规则依赖传播至适用形态/干员，并限制盟约实体只依赖自己的盟约关系，special 变化不污染 exampleShip；`test_rule_only_change_does_not_pollute_enumerated_covenant` |
| Spec 4 / P2 | 每个盟约至少保留一条效果条款。无数据库的两端共同删除条款和参数返回 unknown；合法的空参数关系保持可比；`test_jointly_missing_effect_relations_are_unknown`、`test_legitimately_empty_effect_parameters_remain_comparable` |

内容版本 **8**，SQL 公共接口仍为 **1**，摘要为 `public-relational-records-v5`。v2/v3/v4 仍可按各自旧语义同版本比较，跨语义版本为 unknown。内部 publication_receipt 不进入公共业务摘要或独立业务内容比较，不重写旧数据库与清单。

## 实施与冻结验证

本轮编码子代理仅使用 `ccs-deepseek/deepseek-flash`，未使用其他编码子代理。子代理完成实现和相邻回归后停止写入；主代理收敛集成、补充旧版排序边界、整理文档并独立完成最终门禁。中断的子代理门禁不是验收证据。子代理对上一轮报告的混合改写已移至 `build/ski04/superseded-ski03-report.md`；上一轮报告从实际调用记录恢复，并验证与上一轮交付 SHA256 完全相同，本轮结果单独记录。

- 修改前源码：`build/ski04/before/`、`baseline.json`；差异及逐文件最终 SHA256：`delivery.json`。
- 从修改前副本运行本轮三个 P1 回归：3 个测试方法、6 个失败场景，`content-baseline-red.log`。名册反例首次失败：`audit-red.log`。修复后本轮 CLI 相邻回归 13/13：`targeted-green.log`，名册专项 3/3：`audit-green.log`。其他编辑中的诊断日志不作为最终验收。
- 最终命令：`python -B -X utf8 scripts/check_knowledge.py --report build/ski04/final-checks.json`。**178/178**，165.909 秒，退出 0，accepted=true；原 154 项保留，新增 24 项。**46 个门禁输入 before/after 一致**，最终交付时再次核对当前磁盘 SHA256。
- 隔离构建：使用既有 `build/ski02/bundle.json` 与 `build/ski02/source-root`，新存储仅为 `build/ski04/store`，版本 ski-review04-01、ski-review04-02。两次构建及两次独立审计退出 0，命令与结果见 `rebuild-checks.json`、`build-0{1,2}.json`、`audit-0{1,2}.json`。26 盟约、143 干员、286 形态、484 成员关系、329 特质，归一业务 SHA256 均为 `3436f729ea4573eb7d75d1f6d1352f23dd6f80cee74b26e293772d604785773e`。
- 公开入口复核：`python -B -X utf8 build/ski04/verify_public.py`，结果 `public-verification.json`。隔离 store 默认选择 ski-review04-02，来源证据可用；v2/v3/v4/v5 各自同版本均 comparable、记录均 same，跨版本 unknown；三个实际旧版的显式及固定引用 SQL 均返回 26 盟约。
- **110 个既有历史发布文件 SHA256 未变**；6 个来源目录文件与本轮起始哈希一致，含 bundle 的 7 个固定输入均符合既有来源基线。原历史 store 不添加本轮新版本，未修改其发布计数器。
- `git diff --check` 通过，HEAD 未变。没有执行远程 CI、正式双轴复审或真实游戏测试。

## 边界与成本

语义提取仍是针对已标注来源表达的词法检查，不是自然语言推理或游戏规则执行器。名册识别针对固定 Wiki 归档；页面结构变化需要重新核验。计数器丢失且缺少可证明连续性的发布历史时拒绝发布，旧无回执快照仍可显式或固定读取，不据不确定顺序自动宣称最新。结构和哈希核对不能认证有写权限者同时伪造的全部未签名归档。

名册索引按 DOM 行数线性扫描，索引空间按干员数增长；删除了按每名干员重复扫描名册的路径。顺序恢复按现有发布数扫描，不按最大声明序号分配空间。摘要仍是离线逐实体扫描业务关系，最坏为实体数与关系数的乘积；本轮不改变 SQL 只读权限。
