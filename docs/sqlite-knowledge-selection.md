# SQLite 知识版本选择与固定引用

统一 CLI `scripts/knowledge.py` 的 `select` 与 `sql` 共用选择规则；不联网更新、不推断客户端适用，不接入局面观测。`SQL_INTERFACE_VERSION` 的精确相等代表当前公共查询语义兼容；SQL 能执行不构成兼容依据，兼容也不保证规则内容相同。

## 默认与显式请求

```powershell
python scripts/knowledge.py select --store STORE --season act3autochess --sequence V3_1
python scripts/knowledge.py sql --store STORE --season act3autochess --sequence V3_1 --query "SELECT name FROM covenants"
python scripts/knowledge.py sql --store STORE --snapshot-id OLD --query "SELECT name FROM covenants"
```

默认请求必须明确赛季与序列，只选择该上下文中接口兼容、通过完整打开校验的正式目录。按独立清单的 `publication_order` 从大到小选择，不使用 mtime；pending、损坏、不完整或不兼容候选被跳过。内容导入版本 8 起的数据库回执必须与清单快照标识和序号一致，单纯修改清单序号不会改变默认选择。打开有效数据库但原始证据丢失时仍允许选择并返回 `evidence_unavailable`。

候选发现直接读取权威 `manifest.json` 的前 64 KiB，逐个解码顶层字段，取得格式、上下文、接口和发布序号后停止，不反序列化后面的大型记录摘要。快速路径适用于构建器生成的标准键排序清单，已有同格式历史快照也受益，无需改写。前缀不足、字段次序不同或解析失败时回退完整清单。选中后仍完整解析清单并校验数据库，坏尾部不会因此被接受；发现值与完整校验结果不符时使用完整清单重新发现。没有独立缓存或缓存失效判断；遗留的 `publication.json` 不参与选择。

显式请求的有效历史库始终被采用。可同时提供赛季与序列作为约束；与显式库不一致时拒绝请求。若旧库缺失或损坏，仅当独立清单仍能证明旧标识、赛季、序列、查询接口与发布顺序时，才寻找同上下文、接口兼容且发布序号**严格更新**的有效正式版本。即使调用方提供上下文，也不能由缺失旧清单猜测发布顺序或兼容性；不使用更旧、跨赛季、跨序列或不兼容版本代替。

成功结果同时返回 `requested_snapshot_id`（默认请求为 null）、`actual_snapshot_id`、`snapshot_id`（实际标识）、`selection_reason`、`metadata`、`coverage`、`sources`、`evidence_available` 和 `warnings`。`selection_reason` 为 `latest_compatible`、`explicit`、`requested_snapshot_invalid` 或 `pinned`。替代返回 `snapshot_replaced` 警告，含原请求、实际标识和旧库拒绝原因代码；同时返回 `comparison`，提供请求与实际版本的记录差异或明确未知。规则可能变化，脚本正确性与复用范围由作者判断，不能从接口兼容推断未变。显式比较与结果语义见[记录比较与局部复用](sqlite-knowledge-comparison.md)。

不可用退出码为 1，JSON 包含 `status: error`、`availability: unavailable`、`actual_snapshot_id: null` 与具体错误代码，无 `rows`。默认无可用库为 `knowledge_unavailable`；显式库无法替代时保留 `snapshot_missing`、`snapshot_invalid` 或 `interface_unsupported` 的原始原因。正常空查询是退出码 0、`status: ok`、`rows: []`。SQL 自身被拒绝使用 `sql_rejected`，与知识不可用分别表达。

## 一次分析固定实际版本

单独使用 `--snapshot-id` 仍允许旧库失效后的替代，不能作为跨命令固定引用。消费者在分析开始时保存一次成功选择结果，之后所有查询都传入同一个选择文件：

```powershell
python scripts/knowledge.py select --store STORE --season act3autochess --sequence V3_1 > selection.json
# 检查选择命令退出码为 0 后再进行查询。
python scripts/knowledge.py sql --store STORE --selection selection.json --query "SELECT name FROM covenants"
```

`--selection` 接受整个成功选择结果或其 `selection` 对象；读取路径由调用者提供，CLI 不写选择文件。可复用引用公共格式：

```json
{
  "format_version": 1,
  "snapshot_id": "chosen-publication",
  "database_sha256": "64-character-sha256",
  "season": "act3autochess",
  "sequence": "V3_1",
  "sql_interface_version": 1
}
```

固定引用必须与打开后的数据库哈希和完整上下文严格一致。新发布不会切换固定引用；固定库丢失、损坏、哈希或上下文不匹配时返回 `pinned_unavailable`，**不执行替代**。固定请求的 `requested_snapshot_id` 指固定对象本身，之前替代过程可从保存的原始选择结果追踪。`--selection` 不能与 `--snapshot-id` 或赛季／序列选项混用。选择对象不是认证签名；其用途是在本地记录预期内容，消费者应保存自己确认过的选择结果。

`open_selected_snapshot(store, snapshot_id=None, season=None, sequence=None, selection=None)` 为读取组件提供上下文管理器，返回 `(opened, selection_result)`。一次管理器生命周期内只打开并使用已选中的连接；调用方不得捕获 SQL 错误后触发重新选择。`selection` 参数是上述 JSON 文件路径。标准 SQLite 客户端直接打开数据库时自行承担只读配置、版本检查与固定引用，不自动获得替代提醒。

## 验证范围

```powershell
python scripts/test_knowledge_sqlite_selection.py
```

11 个测试使用固定合成材料和可区分规则版本，覆盖发布顺序而非 mtime、显式旧版保持、发布后固定引用、固定库丢失、缺失／损坏替代与提醒、空查询和不可用区分、严格更新条件、跨赛季／跨序列／接口不兼容／pending／损坏排除、保留清单必要元数据缺失、固定引用哈希和上下文、畸形清单以及公共 `operator_forms` 视图缺失拒绝。另记录实际候选发现函数的物理读取大小，确认大型标准清单仅读取 64 KiB 前缀，验证非标准字段布局回退完整读取，以及直接修改权威发布顺序时的选择结果。范围是本地知识生命周期，不证明全量来源覆盖、游戏规则正确性、当前客户端适用性或策略正确性。

发现阶段扫描 N 个正式目录，标准清单每份最多读取 64 KiB，非标准布局或前缀不足时额外读取完整清单；排序为 O(N log N)，候选列表空间为 O(N)，随后按需执行候选的完整清单与数据库校验。数据库哈希与完整性检查成本随候选文件大小增长；当前校验复用既有读取实现，哈希读取使用与数据库文件大小同阶的临时内存。没有逐条 SQL 重新解析 HTML。


SKI04 新发布（内容版本 8）在打开时校验数据库内发布顺序回执。旧无回执发布的默认排序还需要有效的本地计数器上界；计数器缺失或顺序越界时跳过该候选。旧数据库的显式读取及哈希固定引用保持兼容。顺序无法确认时不会把“库可读”解释为“最新”。详见[生命周期](sqlite-knowledge-lifecycle.md)。
