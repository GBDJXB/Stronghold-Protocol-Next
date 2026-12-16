# 静态知识验证

默认入口 `pwsh -File scripts/check-knowledge.ps1`，CI 运行同一个 Python 门禁。它发现 `scripts/test_knowledge*.py`，包括固定来源片段、合成场景和工具回归；源码及 `scripts/fixtures/knowledge-fixed/` 的全部文件参与前后 SHA256。归档样本只做字节指纹，不按源码空白规则重写。

## 独立预期

固定来源片段与人工预期位于 `scripts/fixtures/knowledge-fixed/`，出处、原文件哈希、裁剪方式和语义标注随样本保存。测试经公开 CLI 构建和 SQL 查询，预期不由导入器生成。它验证选定的真实语法，不代表完整来源或当前客户端；完整材料不随 CI 联网获取。

审查者仍需判断共同假设：例如导入和审计都按相同 CSS 模式去除隐藏内容，即使代码分开，也可能同时误判。手工标注可见文本与数值绑定用于提供不同来源的预期。

## 不变量与反例

下面是已有可执行覆盖的定位表，不表示每个不变量与每种破坏方式的笛卡尔积都已验证。

| 不变量 | 破坏方式 | 自动检查 |
| --- | --- | --- |
| 盟约效果、所属盟约和特质只包含可见文本。效果保留明确数值及条件 | 隐藏释义进入文本、漏掉资金/技力参数 | `test_knowledge_fixed_sources.py`、`test_knowledge.py`、`test_knowledge_sqlite_operators.py`、`test_knowledge_ski02_audit_gate.py` |
| 成员边双向一致且目标存在 | 单向删除、双向各自重复、删除目标、清空形态集合 | `test_knowledge_invariant_matrix.py` 的来源成员矩阵：6 个场景 |
| 明确参数绑定正确对象、事件、条件 | 同值集合互换普通/精锐、触发事件、同一行或跨行条件 | `test_knowledge_sqlite_complete.py` 的参数上下文回归 |
| 空选择不能绕过完整来源校验 | 空 operator_ids、空形态加悬空边 | 同文件的 empty_operator_selection 回归 |
| 公开契约独立于业务摘要 | 删表、改列、表替换成同列视图，同时更新数据库哈希 | `test_knowledge_invariant_matrix.py` 的契约矩阵：3 个场景 |
| 自报清单不能缩小接口范围 | 删业务表/视图并移除摘要条目 | `test_knowledge_sqlite_contract.py` |
| 默认选择跳过不合法候选 | 损坏新库公共契约、非法目录 ID | 契约矩阵与 `test_knowledge_sqlite_history.py` |
| 快照身份在 Windows 可表示 | 尾点、设备保留名及扩展形式 | `test_knowledge.py`、`test_knowledge_sqlite_history.py` |
| 比较摘要覆盖每个形态的特质和每个干员的 Wiki 特质及形态 | 两端删除全部特质关系、单个形态的特质关系、全部 Wiki 特质或某干员的所有形态 | `test_knowledge_ski03.py` |

构建拒绝类矩阵检查未创建新发布目录、保留原快照字节并仍能公开查询；损坏既有库的矩阵检查显式查询拒绝及默认选择回退。测试改动输入后同步其来源哈希，避免仅因哈希不符而“碰巧拒绝”。

SKI code-review 02 的新增回归在 `test_knowledge_ski02_*.py`：参数触发对象/角色和空白变体、完整来源集合、适用规则矛盾、缺项摘要、形态摘要隔离、深嵌套历史、发布序号边界、来源元数据一致性、四类来源关联完整性，以及门禁扫描异常覆盖旧成功报告。完整审计还逐项核对来源关联的实体、来源 ID、角色和 locator；外键检查本身不能证明应存在的边没有遗漏。

门禁在第一次源扫描前原子写入本次 `accepted=false`，最终扫描失败也写失败结果。报告目标不可写时检查返回失败并说明，不能将磁盘上旧报告当作本次成功。

## 完整固定材料审计

已有完整材料时，独立入口为：

```powershell
python -B -X utf8 scripts/validate_knowledge_sqlite_complete.py --source-root <材料目录> --database <本次数据库> --compare <第二次重建数据库> --output build/full-source-audit.json
```

该入口只读取本地固定材料和数据库，核验来源哈希、全量身份/关系/文本及指定明确参数，比较两次规范化业务内容。它需要先完成两次构建，不能以两个旧库的审计替代本次源码验收。完整材料审计与默认样本测试分别报告；未执行前者时明确标注。它们均不替代真实游戏、截图或 OCR 验收。
