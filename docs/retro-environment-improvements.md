# 静态知识实现环境改进

本文件保留两轮环境改进记录，下面的第一轮数量是历史结果。所有仓库修改位于 `static-knowledge-integration` 工作区，未提交或推送。

## 第二轮改进

本轮承接第二次 retro 的五项建议，不改变知识导入及查询业务。

| 建议 | 落实 |
| --- | --- |
| 真实固定来源进入自动验收 | `scripts/fixtures/knowledge-fixed/` 保存五个盟约的真实效果片段、结构化来源片段、哈希与人工预期；`test_knowledge_fixed_sources.py` 随默认 unittest discovery 在本地与 CI 执行 |
| 不变量与破坏方式矩阵 | 新增成员关系 6 场景、公开契约 3 场景，覆盖删除、重复、空集合、目标缺失及更新自报哈希后仍拒绝损坏库；现有参数互换、清单省略、非法身份回归统一索引 |
| 独立审计边界 | reviewer 标准要求追溯人工预期，识别导入与审计的共同假设；[验证说明](knowledge-validation.md) 区分小样本、完整材料审计和真实游戏验收 |
| 冻结交接 | 实施流程规定编辑权、最终文件清单与哈希交接、冻结通知、集成者启动跨模块测试及重新编辑使批次失效；本轮按此交接后运行统一门禁 |
| 有界历史读取 | `scripts/thread_messages.py` 默认仅返回消息与分页游标，限制消息条数、单条及总字符数；`--item ID` 显式展开指定项；任务上下文指向最新修复记录 |

完整材料审计保留已有显式入口，见验证说明；固定片段的公开来源、裁剪和人工预期依据随样本保存。CI 继续复用现有门禁，无需增加网络数据获取或第二套检查流程。固定样本全部参与前后指纹，原始归档字节不作源码格式化。

本轮验证：

- 默认统一门禁 **118/118 通过**，121.752 秒，退出码 0，`accepted=true`；报告 `build/retro2-knowledge-checks.json`，日志 `build/retro2-final-tests.log`，冻结输入前后 SHA256 相同。
- 固定来源专项 4/4 通过；隔离恢复隐藏释义旧行为时 1 项失败，移除明确参数提取时 3 个盟约子测试失败。证据在 `build/retro2-fixture/`，原档与切片逐一比对记录为 `source-verification.json`。
- 反例矩阵 2 个测试方法、9 个场景通过；检查门禁 6/6、历史工具 9/9 通过，均再次包含在最终 118 项内，未将场景数重复计为测试数。
- 对真实 `read_thread` 返回执行历史筛选：输入约 3.8 万字符，输出不超过 1,800 字符的合法 JSON，保留原分页游标并显式标注截断；证据 `build/retro2-history/real-response.json` / `real-summary.json`。
- 两个代理交付的 12 个文件在最终门禁前核对交付 SHA256，证据 `build/retro2-handoff-verification.json`。8 个知识业务模块与第二轮修复验收的 SHA256 相同，证据 `build/retro2-business-unchanged.json`。
- 只读交叉检查未发现具体阻断问题；导航目标存在，`git diff --check` 通过。未触发远端 CI，未重新构建完整材料或运行完整材料审计；本轮业务源码未变，默认真实片段回归不等于完整材料审计。未进行真实游戏、截图或 OCR 验收。

本轮仅修改仓库内测试、工具和文档，未再次修改全局技能、AGENTS、hooks 或 Git 配置，未提交或推送。根代理基线副本在 `build/retro2-root-before/`，最终交付清单在 `build/retro2-root-delivery.json`。

## 第一轮改进（历史记录）

| 复盘项 | 已落实内容 |
| --- | --- |
| 统一检查入口 | `scripts/check-knowledge.ps1` 调用 `scripts/check_knowledge.py`，运行语法、空白检查和全部 `test_knowledge*.py` 合成测试；GitHub Actions 复用该入口 |
| 固定源码验收 | 记录检查输入文件集合及前后 SHA256；失败或文件变化时返回非零，JSON 报告中的 `accepted` 为 false |
| 未提交模式 | 全局 `implement-spec` 保留原调用策略，增加已有 dirty 输入、文件交付清单、基线/交付哈希、冲突协调及验证备份后清理协议 |
| 工作区导航 | AGENTS 两条短指针连接实施流程及 reviewer 标准；任务目录记录实际 spec、tickets、设计与检查路径，并明确跨工作区缺失项 |
| 审查判断 | `CODING_STANDARDS.md` 记录权威/派生一致性、双向关系范围、平台路径冲突、缓存过滤/排序与回退等跨文件判断 |
| 工具及诊断 | 历史默认摘要及分页读取；两处 CLI 测试辅助函数在退出码或 JSON 错误时输出命令、退出码、stdout、stderr |

## 使用与边界

执行 `pwsh -File scripts/check-knowledge.ps1`；快速静态检查增加 `-StaticOnly`。输出报告为 `build/knowledge-checks.json`，控制台日志可单独重定向保存。输入范围由 fingerprint 函数定义，包含脚本、Python 源码/测试、依赖清单及 CI 配置；文件扫描与哈希的时间复杂度为 O(B)，报告空间为 O(F)，B 为这些文件总字节数，F 为文件数。测试耗时另计。

前后哈希不能发现运行中修改后又还原的短暂变化，因此最终验收期间需停止编辑。此门禁覆盖静态知识，不替代原生 C++、真实截图或 OCR 验收。没有修改全局 hooks 或 Git 配置。

CI 使用官方 [checkout v4](https://github.com/actions/checkout/tree/v4)、[setup-python v5](https://github.com/actions/setup-python/tree/v5) 和 [upload-artifact v4](https://github.com/actions/upload-artifact/tree/v4)。本轮只验证本地入口与 YAML 结构，未触发远端工作流。

## 技能更新记录

原技能 SHA256：`5fa2af32989b3904909dc5facbe772b42faa5f9eceb65f2a94fc006251e88f81`；更新后：`f517e96b7fbcb906bf5de4d07c06ec3bd269ea7a2b8730019e4f652fa2ec2747`。备份与拟稿分别在本工作区的 `build/implement-spec-SKILL.before.md` 和 `build/implement-spec-SKILL.md`。

skill-creator 的 quick_validate 不接受技能原有 `disable-model-invocation` 字段。本轮保留该字段及其 true 值，单独解析确认；临时副本只排除该字段后，其余字段与正文通过 quick_validate。不能将这解释为原文件未经调整便通过了该校验器。

## 验证

- 5 项门禁与错误诊断回归检查通过：稳定成功、源码变化、测试失败、新增文件、无 JSON 的失败输出。
- PowerShell 静态入口通过；新增导航链接存在；工作流 YAML 可解析，触发器及复用命令核对通过。
- 全量离线检查：86/86 通过，耗时 342.992 秒；24 个检查输入文件的前后 SHA256 完全一致，`accepted=true`。日志为 `build/retro-knowledge-checks.log`，报告为 `build/knowledge-checks.json`。
- 只读交叉检查未发现具体可行动问题。
