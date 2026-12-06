# SQLite 静态知识公共契约（接口 1）

从固定 PRTS 材料离线构建 SQLite 知识快照，支持自编只读 SQL、完整规程序列 I 内容、历史版本选择和固定知识引用。已核对的完整来源范围为 `act3autochess / V3_1`（单页 Wiki 布局）和 `act3autochess / V3_1_1`（2026-12 拆分 Wiki 布局）；两者是同一赛季的不同序列，分别发布为独立快照，不互相继承记录。同时支持明确声明的局部数据集。不检测客户端版本。原 JSON `build/query/candidates` 命令保持原义，SQLite 快照必须使用新标识。

- [完整内容、条件参数和资源索引](knowledge-sqlite-complete.md)
- [干员身份、普通／精锐形态、成员关系与特质](knowledge-sqlite-operators.md)
- [不可覆盖发布、独立清单和失败隔离](sqlite-knowledge-lifecycle.md)
- [默认版本、旧版替代和固定引用](sqlite-knowledge-selection.md)
- [记录差异与脚本依赖判断](sqlite-knowledge-comparison.md)

## 离线入口

```powershell
python -X utf8 scripts/knowledge.py sqlite-build --manifest bundle.json --store STORE --snapshot-id sqlite-example-1
python -X utf8 scripts/knowledge.py sql --store STORE --snapshot-id sqlite-example-1 --query "SELECT name, activation_count, effect_source_text FROM covenants WHERE activation_count >= 3"
python -X utf8 scripts/knowledge.py sql --store STORE --season act3autochess --sequence V3_1 --query "SELECT name,form_state FROM operator_forms WHERE name='黑键'"
```

构建输入是 JSON bundle，格式如下。相对来源路径相对于 bundle 文件。来源材料必须已固定在本地，不联网抓取。

```json
{
  "format_version": 1,
  "applicability": {"season": "act3autochess", "sequence": "V3_1", "client_build": null},
  "coverage": {"scope": "partial", "covenant_ids": ["yanShip"]},
  "sources": [
    {
      "source_id": "wiki", "kind": "wiki_html", "path": "record.html",
      "url": "https://prts.wiki/w/卫戍协议·规程/PRTS盟约记录",
      "acquired_at": null, "acquired_date": "2026-11-15",
      "acquisition_note": "研究记录仅提供日期；填写实际证据所支持的精度",
      "sha256": "填写固定文件原始字节的 SHA256", "revision": 450448,
      "attribution": "PRTS贡献者；游戏原文归原权利人",
      "limitations": ["Wiki 模板依赖修订未知；客户端构建未知"]
    },
    {
      "source_id": "activity", "kind": "activity_json", "path": "activity_table.json",
      "url": "https://torappu.prts.wiki/gamedata/latest/excel/activity_table.json",
      "acquired_at": null, "acquired_date": "2026-11-15",
      "acquisition_note": "研究记录仅提供日期；latest 是可变地址，以字节哈希固定材料",
      "sha256": "填写固定文件原始字节的 SHA256", "revision": null,
      "attribution": "PRTS镜像；游戏原文归原权利人",
      "limitations": ["镜像修订与客户端构建未知；不据此认定当前客户端适用"]
    }
  ]
}
```

必须恰好一份 `activity_json`。Wiki 来源按其页面承担的内容角色区分：`wiki_html` 是同时含盟约卡与干员名册的单页（2026-11 及以前的 `PRTS盟约记录` 布局）；`wiki_covenant_html`（`PRTS盟约记录/盟约报告`）只含盟约卡，`wiki_roster_html`（`PRTS盟约记录/干员数据库`）只含名册，对应 2026-12 起的拆分布局。盟约卡角色必须恰好由一份来源提供；导入干员或完整构建时，名册角色也必须恰好一份；同一角色出现两份（包括 `wiki_html` 与拆分页混用）即拒绝。每条记录的 `source_id` 与 locator 指向实际承载它的页面：盟约效果与图标指向盟约卡页，干员特质原文、名册定位与头像指向名册页。名册表格按「干员数据库」章节和 `预设/原型干员、盟约、特质` 表头识别，不再要求表格处于折叠状态。导入干员时提供 `character_json`，涉及模板身份时提供 `char_patch_json`；`coverage.operator_ids` 使用来源 `charId/tmplId`。完整构建须明确列出该来源赛季的全部盟约和适用干员，并设置 `coverage.scope=complete`，通过内容核验后才发布完整标志，详见完整内容文档。来源 ID 仅含 ASCII 字母、数字、下划线或短横线。若精确获取时刻已知，可填写含时区的 ISO `acquired_at`；未知时必须填写 `acquired_date` 与 `acquisition_note`，不得将 Last-Modified 当作获取时刻。Wiki `revision` 必须与固定 HTML 中的 `wgRevisionId` 一致；无修订则为 null。每份来源必须明确记录限制。

## 公共 SQL 关系

| 关系 | 字段与语义 |
|---|---|
| `snapshot_metadata` | 单行：`snapshot_id, season, sequence, client_build, content_version, sql_interface_version, bundle_format_version`。`content_version` 为不可覆盖的快照标识，与 SQL 接口版本独立；清单另记导入器内容版本。来源修订不是客户端构建。 |
| `coverage` | 单行：`scope`；`covenants_complete, operators_complete, forms_complete, members_complete, traits_complete, resources_complete` 为 0/1。局部构建均为 0，完整构建全部核验成功后为 1。 |
| `sources` | `source_id, kind, url, acquired_at, acquired_date, acquisition_note, sha256, revision, attribution, evidence_path`。revision 按来源解释，为不透明文本或 null。 |
| `source_limitations` | `source_id, limitation_index, limitation`，按来源关联限制与未知依赖。 |
| `covenants` | `covenant_id, name, activation_count, effect_source_text, source_description`。ID 来自指定赛季 `bondId`；count 是双方确认的激活人数；effect 是 Wiki 完整可见效果文本，保留换行；description 是 JSON 原始概述（包括原格式标记），不代替完整效果。 |
| `covenant_conditions` | `covenant_id, activation_condition, activation_template`。后两者是来源代码，不假设代码可执行或与自然语言条件完全等价。 |
| `covenant_condition_parameters` | `covenant_id, parameter_index, source_value`。按来源顺序保存字符串参数，不猜测数值单位或黑板语义。 |
| `covenant_sources` | `covenant_id, source_id, locator, role`。role 区分 `complete_effect_text` 与 `identity_and_activation`；locator 定位固定证据。 |

身份在快照的赛季/序列内解释，不凭同名推断跨赛季等价。当前未导入的实体与成员关系不能解释为游戏中不存在。需要依赖来源和覆盖元数据判断查询空结果的范围。

```sql
SELECT c.name, c.effect_source_text, s.url, s.sha256, p.locator
FROM covenants AS c
JOIN covenant_sources AS p USING (covenant_id)
JOIN sources AS s USING (source_id)
WHERE p.role = 'complete_effect_text';

SELECT activation_count, COUNT(*) AS covenant_count
FROM covenants GROUP BY activation_count;
```

## 产物、只读和错误

发布目录为 `STORE/ID/`，内含 `knowledge.sqlite3`、独立 `manifest.json` 及 `evidence/` 原始字节。构建先在隐藏临时目录解析、校验、建立约束及关系，再重命名发布；同一 ID 不覆盖，失败不暴露可用半成品。清单记录数据库哈希及来源信息。哈希用于检测损坏，不是抵抗可同时替换库与清单的攻击者的签名。

统一入口可明确指定快照，或在明确的赛季／序列内选择最新兼容版本；可保存选择结果供一次运行固定使用。校验数据库哈希、完整性和接口后，以 SQLite `mode=ro` 打开，并启用 `query_only` 和 authorizer。拒绝 ATTACH、写入、DDL、事务控制、PRAGMA、扩展加载等操作，支持 SELECT、WITH、筛选、连接与聚合。查询最多返回 10000 行，`truncated` 明确表示截断；执行步数也有上限，过长查询会报错。数据库与来源字节不会由查询修改。

成功 JSON 包含 `status:ok`、快照及适用信息、覆盖、来源、`evidence_available`、`columns`、按列排列的 `rows`、`row_count` 与 `truncated`。正常空结果是 `rows:[]`、退出码 0。二进制值返回 `{"sqlite_blob_hex":"..."}`。失败退出码 1，`status:error` 并返回 `code`：`snapshot_missing`、`snapshot_invalid`、`interface_unsupported`、`sql_rejected`；构建失败是 `build_rejected`。原始证据缺失或哈希不符只使 `evidence_available:false`，有效数据库仍可查询。

标准 SQLite 客户端可直接查询以上关系，自行使用只读模式并检查接口版本。例如 Python：

```python
import sqlite3
from contextlib import closing
from pathlib import Path

database = Path('STORE/sqlite-example-1/knowledge.sqlite3').resolve()
with closing(sqlite3.connect(database.as_uri() + '?mode=ro', uri=True)) as db:
    version = db.execute('SELECT sql_interface_version FROM snapshot_metadata').fetchone()[0]
    if version != 1:
        raise ValueError('Unsupported SQL interface')
    print(db.execute('SELECT name, effect_source_text FROM covenants').fetchall())
```

标准客户端没有统一入口的校验、元数据包装、执行资源限制或替代提醒。固定来源的全局名称表不会替代赛季筛选；新增关系保持既有字段语义，语义不兼容时必须变更接口版本。接口兼容不代表规则未变，记录差异与脚本是否需要修改分别判断。

## 已验证范围

统一读取入口按接口版本独立核验公共表、视图及列名，校验范围由代码契约定义，不由快照清单的业务摘要决定。缺失来源关联表等公共关系时，即使数据库哈希已更新，也不能被视为接口兼容的候选。后续修复与新快照验收见[第二轮审查修复](static-knowledge-sqlite-review-round2.md)。

`python -B -X utf8 -m unittest discover -s scripts -p 'test_knowledge*.py'` 验证离线 CLI 和标准 SQLite 公共契约，使用合成材料覆盖异常、版本及差异路径。真实材料另经独立逐项核对，包含 26 个盟约、143 名干员、286 个形态、484 条成员边、329 个引用特质及 169 个资源索引；两次构建的规范化业务内容一致。具体固定哈希、命令、来源未知项与验证限制见完整内容文档和本地 `build/sqlite-complete/validation.json`。未进行当前客户端、SR/OCR、真实游戏截图、图像匹配或输入测试。

## V3_1_1 更新与拆分 Wiki 布局（2026-12-05）

PRTS 在 2026-11 底把 `PRTS盟约记录` 拆为 `盟约报告`（修订 457327）和 `干员数据库`（修订 456741）两页，名册表格不再折叠；镜像 gamedata（Last-Modified 2026-12-02）新增序列 `act3autochess/V3_1_1`，原 `V3_1` 仅多出 4 个训练数据 `conditionType: null` 字段。旧版「卫戍协议:盟约」`act1autochess`、`act2autochess` 和 2024 年 `act1vautochess` 位于其他活动键下，构建只按 bundle 指定的赛季与序列读取。

导入器按 Wiki 来源种类的内容角色读取两页，见上文 bundle 说明。新增 `scripts/test_knowledge_sqlite_split_wiki.py` 在拆分布局下重跑干员公共契约，并验证每个角色恰好一页、混用或缺页即拒绝；改动前观察到 7 个测试因 `unsupported source kind` 失败。完整 `python -B -X utf8 -m unittest discover -s scripts -p 'test_knowledge*.py'` 为 186 个测试通过。用旧单页材料 `build/ski02/bundle.json` 重建 V3_1，原 V3_1 独立核验通过，业务内容与已验收的 `ski-review04-01` 一致。

V3_1_1 的本地材料、`prepare.py`、`bundle.json`、两次完整发布 `v3-1-1-01`/`v3-1-1-02` 及独立核验 `audit.py`/`audit.json` 位于忽略目录 `build/v3_1_1/`。核验不调用导入器代码，从原始字节推导期望：26 盟约、144 干员、288 形态、506 条成员边、339 特质、170 资源索引；全部来源哈希、序列隔离（所有 activity 定位均为 `V3_1_1`，V3_1 已删除的 16 个特质不在库中）、效果与特质原文、成员关系、原始黑板参数及两次构建的规范化业务内容一致。`scripts/validate_knowledge_sqlite_complete.py` 仍只适用于 V3_1 单页材料。效果条款、结构化参数、增益目标等派生表只由两次构建一致性覆盖，未逐项对照原文；未验证当前客户端适用性。
