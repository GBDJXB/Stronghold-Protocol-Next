# SQLite 静态知识：追加审查修复

本文为第一轮修复记录；最新六项问题与新快照验证见[第二轮审查修复](static-knowledge-sqlite-review-round2.md)。历史测试结果不代替后续验收。

审查来源：[审查 static-knowledge-integration](codex://threads/01a1ec02-80ce-7e12-b785-587eaabfe041)。修复范围为集成工作区中5个独立问题，保持未提交、未推送；不修改原始来源及已发布快照。

| 问题 | 修复与回归 |
| --- | --- |
| P1：Windows 来源 Game/game 覆盖证据文件 | 证据按构建内序号命名，来源ID保持；逐文件验证哈希、路径大小写不冲突及首次查询 evidence_available=true |
| P1：盟约卡与干员表成员冲突仍可完整发布 | 复用双向成员校验，再与结构化关系核对；完整模式拒绝额外未知成员。缺失、改名、重复、额外成员4种回归均先复现错误发布，再确认拒绝；规则型盟约继续单独处理 |
| P2：输入覆盖标志与数据库不一致 | 发布前严格核对原始声明，以数据库实际覆盖记录生成清单和成功结果；partial/complete矛盾均拒绝，正式ID可重试 |
| P2：迅捷明确技力数值不可查询 | 增加 sp_recovery / skill_point 和 covenant_layer_threshold / covenant_layer，保留整个效果原文作为条件上下文；12/15点技力及40层可通过公共SQL筛选，不求值概率公式 |
| P3：发现版本反序列化全部历史摘要 | 直接从权威manifest读取有限的元数据前缀，选中后仍完整验证；大字段前置或非标准排列时回退完整解析，无重复的选择元数据 |

内容导入版本由3升至4，SQL接口仍为1。标准排序的新旧清单均可使用快速路径；不回写历史。最初尝试的提示文件在交叉复核中暴露错误降序问题，最终实现取消该提示，保留权威清单作为唯一顺序来源。非标准格式的清单仍可能需要完整读取。

## 复现与验证

新增CLI回归均观察过修复前的失败。独立来源核验新增迅捷数值与条件断言，对旧 full-08 明确失败；对新 review-fix-01 通过。此前报告中的74项与双轴复核为前一轮记录，不能替代本轮结果。

- 两次固定来源构建 `review-fix-01` / `review-fix-02` 均通过增强独立来源核验，26盟约、143干员、286形态、484成员边、329引用特质、169资源索引保持对应；[两次对照报告](../build/sqlite-complete/review-fix-validation-02.json)。
- 两次规范化业务SHA256均为 `98dd9ef5d7335fc2f214fc6ec26058cdfdd929fb212b9dd697adc247d0edb8b4`。显式跨版本比较为comparable，全部实体与关系为same；[比较报告](../build/sqlite-complete/review-fix-comparison.json)。
- 最终默认选择返回 `review-fix-02`，`evidence_available=true`；迅捷公开SQL返回12/15点技力和40层门槛及概率表达式；[SQL结果](../build/sqlite-complete/review-fix-query.json)、[选择结果](../build/sqlite-complete/review-fix-selection.json)。
- 本地10份新旧清单共22,472,501字节，前缀发现读取上限655,360字节，未触发完整解析回退；这是读取量核对，不宣称已测大量版本的延迟基准。[发现核对](../build/sqlite-complete/review-fix-discovery.json)。
- 改动期间启动的81项批次不作为最终验收：两项已撤销的提示文件测试因代码切换失败，另有一次子进程stdout为空导致JSON解码失败，该只读限制用例单独重跑通过。最终实现冻结后分别重新运行SQLite和旧JSON套件，结果记录于下方。

源码保持未提交、未推送。未运行真实游戏、截图、OCR/SR或媒体匹配；本轮不认证当前客户端适用性。

## 最终代码验证

- 冻结实现后 `python -B -X utf8 -m unittest discover -s scripts -p 'test_knowledge_sqlite*.py' -v`：**55/55通过**，206.620秒；[最终SQLite日志](../build/sqlite-review-fix-final-tests.log)。
- 14个相关Python文件编译检查通过；tracked diff及18个相关新增源码/文档文件空白检查通过。未修改全局Git配置。
- 交叉只读复核确认旧提示错误排序路径已移除，并核对标准大中文清单及摘要前置的旧布局；未发现普通生成格式的新兼容错误。本轮未重新执行双轴code-review技能，不把上述交叉检查表述为完整双轴审查。
- 冻结实现后旧JSON入口 `python -B -X utf8 -m unittest discover -s scripts -p 'test_knowledge.py' -v`：**26/26通过**，149.297秒；[旧JSON日志](../build/sqlite-review-fix-legacy-tests.log)。本轮最终分别运行的两套共81项全部通过。
