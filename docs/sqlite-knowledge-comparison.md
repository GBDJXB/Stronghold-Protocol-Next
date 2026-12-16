# SQLite 知识记录比较与局部复用

统一 CLI 接受显式比较，仅以独立清单作为证据，旧数据库可以不存在：

```powershell
python scripts/knowledge.py compare --store STORE --from-snapshot-id OLD --to-snapshot-id NEW
```

退出码 0、`status=ok` 表示比较请求已处理；应另查 `comparison_status=comparable/partially_comparable/unknown`。`from_snapshot_id`、`to_snapshot_id` 始终保留请求身份；`snapshots.from/to` 返回可用的元数据、覆盖、来源及数据库哈希。比较不打开或替代任一数据库，也不从摘要恢复已删除原文。不合法的快照标识退出码 1，`code=comparison_rejected`。

`entities.covenant/operator/form` 按实体 ID 返回 `same/changed/added/missing/unknown`；`relations.TABLE` 按主键值 JSON 数组返回同样状态。例如 `relations.form_memberships['["elite","exampleShip"]']='missing'` 明确指出哪个成员边不再收录。`same` 包含记录所拥有的规则及相关关系闭包；原文、条件、特质参数、成员／增益边、盟约条款、适用规则、资源地址变化均可影响相关摘要。未受影响的记录仍可为 `same`；同盟约另一干员的头像改变不会使无关干员／形态被标为变化。来源标签、抓取信息与 DOM 定位变化不构成规则变化，仍可在 `snapshots` 的来源信息中追踪。

比较前校验摘要格式、赛季／序列、受支持的 SQL 接口语义、表／列／主键契约及完整身份依据。新构建摘要为 `public-relational-records-v5`：保留 v4 对规则型盟约适用形态与所属干员的依赖，同时把盟约实体限制为自己的条款、适用条件和成员边；另一个规则型盟约即使适用于同一精锐形态，也不会污染该盟约实体的摘要。规则变化仍传播到实际适用的精锐形态与所属干员，普通形态可保持 same。比较器独立要求接口 1 的全部业务关系、列和主键，以及实体库存、每个盟约的条件、适用记录和至少一条效果条款、每个形态的特质关系、每个干员的 Wiki 特质以及每个干员的形态记录；每个效果参数还必须引用保留的 `(covenant_id, clause_index)`，两端共同删除条款和参数不会得到 comparable。

旧 v2 摘要仍可同版本比较，但沿用旧闭包语义，不具备 v3 的形态隔离修正。v2 与 v3 比较返回 `unknown`，不把摘要算法差异解释为规则变化；已有 v1 发布仍可读取，其差异也为未知。不原地更新历史清单。形态和相关边的身份依据仍递归保留所属干员命名空间及作用域。

v2、v3、v4 和 v5 各自可同版本比较；跨摘要语义版本比较均为未知，避免把旧闭包污染或新条款完整性规则解释为记录变化。关系主键先解码、校验各列类型并统一 JSON 拼写，身份映射同步处理；仅空白差异不报告增删，等价重复键和布尔值冒充整数索引会使比较未知。结构与库存校验不等于认证任意被同时伪造的归档。

身份描述包括 `record.table/namespace/scope` 及该公共表的身份字段；形态还含 `operator_id` 引用的完整描述，关系含所引用形态／干员／盟约／特质／资源的描述。相同 ID 的可信身份描述不同，对应状态为 `unknown`，整体为 `partially_comparable`；不按显示名猜测对应关系。清单缺失、畸形、摘要或契约不可比时整体为 `unknown`、记录状态映射为空，`unknown_reasons` 给出原因；空映射在此不证明记录不存在。摘要和清单是本地证据，未经签名，不能防止有写权限者同时伪造整份归档。

`added/missing` 仅表示两个声明覆盖中的收录差异，不表示游戏中新增／删除。报告中的 `limitations` 明确这些边界，不证明当前客户端适用、真实规则无误或策略有效，也不自动判断脚本必须修改。

## 替代后的比较与固定查询

旧库缺失／损坏且保留清单能确定同赛季、接口兼容的更新版本时，`select` 和 `sql` 的结果增加 `comparison`，比较请求版本与实际版本。旧清单有有效选择元数据但没有可比摘要时，替代和查询仍成功，`comparison.comparison_status=unknown`。整个旧清单缺失时，仍按选择契约报告不可用，不猜测替代。固定引用失效不替代。

```powershell
python scripts/knowledge.py select --store STORE --snapshot-id OLD > selection.json
# 先检查退出码、请求/实际标识、comparison、warnings，并由作者决定局部复用。
python scripts/knowledge.py sql --store STORE --selection selection.json --query "SELECT f.name,f.form_state,t.description FROM operator_forms f JOIN form_traits ft USING(form_id) JOIN traits t USING(trait_id) WHERE f.operator_id='char_example'"
```

保存的选择文件固定实际库的哈希与上下文；后续发布不切换它。合法 SQL 返回 `rows=[]` 是成功的空查询，与不可用（退出码 1、无 `rows`）和差异未知（比较状态）分别表达。组件不解析任意 SQL／脚本恢复全部依赖；作者应显式记录所依赖的实体／关系 ID，处理局部缺失，保留未受影响部分，在脚本或临时备注内记录新证据。发现疑似规则错误应报告用户，不回写已发布数据库。

## 验证与成本

```powershell
python scripts/test_knowledge_sqlite_comparison.py -v
python -m unittest discover -s scripts -p 'test_knowledge_sqlite*.py' -v
```

新增 12 个 CLI 行为测试使用固定合成材料，覆盖同 ID 原文／条件／特质／关系变化、实体及特质移除／新增、未变部分、旧库移走、清单／摘要缺失、不可比版本、真实跨赛季构建、真实身份命名空间转换、畸形身份、纯来源变化、资源闭包传播及无关头像隔离。测试保留并核对已有发布字节，复用既有标准 SQL／只读拒写回归；不运行游戏、截图或 SR。真实来源覆盖由独立全量核对另行证明，见全量知识契约。

比较读取两份清单，校验固定深度身份链，并对记录键排序：时间约 `O(M + R log R)`，空间 `O(M + R)`（清单字节 M、记录数 R）。实体摘要构建延续逐实体扫描关系的离线实现，最坏随实体数与关系数乘积增长；本功能没有把完整性校验或 SQL 查询改为写操作。


v5 将规则型盟约依赖限定于适用形态与干员，不从这些形态反向污染无关盟约实体。v4 仍允许同版本比较，并保留其历史依赖传播语义；v2/v3/v4/v5 跨版本比较为 `unknown`，不重写旧发布。无数据库时也要求每个盟约有效果条款，且每个效果参数引用存在的 `(covenant_id, clause_index)`；效果参数关系可以合法为空，必要条款共同缺失不能解释为“未改变”。这些结构检查不能认证同时被伪造的整份未签名归档。
