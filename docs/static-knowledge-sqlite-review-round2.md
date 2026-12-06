# SQLite 静态知识：第二轮审查修复

来源：[审查对话最新复审](codex://threads/01a1ec02-80ce-7e12-b785-587eaabfe041)，2026-11-17 20:26:17 -08:00 的六项发现。本轮继续在 `codex/static-knowledge-sqlite` 的未提交集成工作区修复，不改写原始来源或历史快照；不接入截图、OCR、SR 或游戏输入。

| 发现 | 修复 |
| --- | --- |
| P1 明确数值只按百分比多重集比较 | 支持的参数按条件、触发事件、对象/普通精锐、属性、单位和值交叉核对；JSON 摘要明确断言必须在 Wiki 完整效果中得到支持。仅做词法确认，不求值公式 |
| P1 来源成员边指向不存在形态仍被丢弃 | 遍历来源成员引用，检查目标存在，再核对适用范围内的双向关系；完整构建不能以覆盖标志掩盖悬空边 |
| P2 隐藏 Wiki 释义污染规则 | 从可见效果提取中排除显式隐藏节点及非显示内容，保留可见术语；原始 HTML 字节照常归档 |
| P2 资金与技力参数遗漏 | 增加技力变化、资金获得、购买价格变化、层数间隔及首次门槛的明确记录，连同完整条件上下文返回 |
| P2 Windows 快照 ID 被文件系统规范化 | SQLite 构建、读取、固定引用、比较和发现复用可移植 ID 校验，拒绝尾点及设备保留基名；发现时跳过非法旧目录 |
| P2 公开 SQL 接口依赖摘要自报范围 | 接口 1 独立定义 26 个公共关系、表/视图类型及列名；来源关联等不参与业务摘要的关系也在执行查询前核验 |

内容导入版本由 4 升至 5，SQL 接口仍为 1。百分比参数的公开 `attribute` 继续保持来源原文前缀；内部交叉核对使用的规范化属性不替换该公开语义。未知自然语言、公式执行及任意规则推理不在本次解析范围内。

## 复现证据

- 快照 ID 回归在修改前复现尾点、设备名被接受或错误归类；补充发现回归复现较新 `bad+name` 候选打断默认选择。
- 公开契约回归在修改前 6 项中 5 项失败，包含删表、删列、清单省略校验条目与默认选择错误接受。
- 独立来源审计在旧 `review-fix-02` 的萨尔贡可见规则比较上失败；旧库的远见没有参数记录，不屈没有 `skill_point` 记录。证据为 `build/round2-old-audit.log` 与 `build/round2-old-parameter-symptoms.json`。
- 并行编辑期间的临时语法错误影响过局部测试，该批次全部作废；记录在 `build/round2-id-before/intermediate-tests-invalid.md`，不计为最终验收。

## 验证记录

- 源码冻结后两次固定材料构建 `review-fix-03` / `review-fix-04`，独立审计全部通过。26 盟约、143 干员、286 形态、484 成员边、329 特质和 169 资源索引逐项保持对应；可见效果文本及新增技力、资金、层数参数核对通过。[第二次审计与对照](../build/sqlite-complete/round2-validation-04.json)
- 两次规范化业务 SHA256 都为 `4ce867362617518120d03a6423d9ab83356fa5c7e7b51ede171fa005ad658d6d`；公开 compare 返回 comparable，全部记录为 same。[比较结果](../build/sqlite-complete/round2-comparison.json)
- 公开 SQL 返回不屈 +5 技力及远见 2 资金、两次 -1 资金、10/80/150 层；条件全文随每行保留。默认选择 `review-fix-04`，`evidence_available=true`。[SQL 结果](../build/sqlite-complete/round2-parameters.json)、[选择结果](../build/sqlite-complete/round2-selection.json)
- 62 个既有历史发布文件 SHA256 未变；作为发布顺序计数器的 `.publication.sqlite3` 正常更新，未将该可变文件计为不可变历史。[复核结果](../build/sqlite-complete/round2-public-verification.json)
- 新增回归包含同一行多个条件、逗号前形态/触发条件和空干员 roster 的悬空边；只读交叉复核确认这些最小 CLI 场景均拒绝发布。旧有 10 个接口 1 数据库的独立 schema 核验全部接受。

最终统一门禁 **102/102 通过**，耗时 115.725 秒，退出码 0；26 个检查输入文件的前后 SHA256 完全一致，`accepted=true`。报告为 [round2-knowledge-checks.json](../build/round2-knowledge-checks.json)，日志为 [round2-final-tests.log](../build/round2-final-tests.log)。包括旧 JSON 26 项、SQLite 71 项、检查工具 5 项。

本轮六项发现的回归和固定材料核验已完成；没有重新执行完整双轴 code-review，也不据此宣称不存在其他缺陷。未进行真实游戏、截图、OCR/SR、媒体匹配或当前客户端适用性验证。所有代码继续保持未提交、未推送。

修改前源码副本及 SHA256 分别保存在 `build/round2-id-before/`、`round2-contract-before/`、`round2-content-before/` 和 `round2-root-before/`。历史发布文件的本轮起始哈希记录为 `build/round2-store-before.json`。
