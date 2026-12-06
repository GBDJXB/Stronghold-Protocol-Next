# Ticket02：冻结v7首次有限独立评估

## 结论

**本批未通过，02与整体spec保持needs-info。** 23张候选中11语义正确、11拒识、1误判，21张符合预先固定契约。I120说明浮层被误报为ordinary_in_game，属于不适当画面误接受；I105完整信息页被拒识。不得以普通画面全部正确或21张契约匹配掩盖这两处失败。

本轮只评估冻结v7一次，没有重新编译、修改识别实现、调参、重跑挑选、采集新图、游戏输入或自动提交。本批仍保留为首次独立失败评估证据，**尚未退役用于开发**。若继续据本批修复或选特征，须先由用户决定其用途并另外隔离新组；不能修复后仍称同一组独立通过。

## 计划、指纹与执行证明

交接以 `ticket02-isolated-20261116-103352/HANDOFF.md` 最后追加状态为准：227份兼容存档、31张复核、23张候选、196张未复核，另1张外部参考。阶段历史19／20候选未用作当前数量。

首次推理前保存[评估计划](../.scratch/state-recognition/samples/ticket02-isolated-20261116-103352/evaluation-plan.md)与[预检记录](../.scratch/state-recognition/samples/ticket02-isolated-20261116-103352/preflight.json)。预检全部通过：

- freeze.json列出的7项指纹均一致，包括工作目录exe、分类源码／头文件、评估脚本及当时文档／票快照；同目录冻结exe副本相同。冻结版本 `maa-structure-core-special-v7`，exe SHA256 `AC77ED18297EE67A790DED4797FDC85E5859F789653188682BF47466787D53EC`。
- 四项MAA通用／字符模型及字典指纹与原v7历史报告一致。freeze.json本身未包含这些资产，预检明确以 `decoupling-v7-olddev.json` 的provenance为交叉基线，而非伪称属于原7项冻结；运行时DLL另存当前指纹，没有历史字节快照，不宣称其历史字节一致。实际输出运行时版本均为1.29.0。
- 全227张原图SHA256匹配；frame_id、1920×1200尺寸、请求UTC和来源QPC与清单一致。完整索引及精选投影／资格校验通过，选择策略为curated-reviewed-eligible-only。
- 输入manifest SHA256 `323610C184BAC05ABD127B194EC57E91BC292A655CC92A4267F81F8010272E94`。196张未复核、8张已复核非候选和E001外部参考均不调用分类器；没有查看原图后选择预测或改映射。

使用现有冻结指纹对应评估脚本，显式传入 `stronghold-capture.frozen.exe`，只调用23张curated候选一次。原始输出：[首次冻结报告](../captures/ticket02-isolated-20261116-103352/frozen-v7-independent-first.json)，SHA256 `DF8DC633EA059AE75E0917E20615E35EEBE27ACF2F24A1E4CD358452F7D71287`。

[推理后核对](../.scratch/state-recognition/samples/ticket02-isolated-20261116-103352/postflight.json)确认输出恰为预定23个ID、全为historical、来源及模型指纹一致、冻结资产与输入清单未变化、重跑次数0。此后追加本报告和02／spec进展属于文档记录更新，不改写freeze及推理前快照。只读独立复核也确认预检、候选集合和下列计数。

## 逐类结果

| 人工语义 | 张数 | 正确分类 | 拒识 | 误判 | 契约匹配 | 误报普通局内 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| ordinary_in_game | 6 | 6 | 0 | 0 | 6 | 0 |
| out_of_game | 3 | 3 | 0 | 0 | 3 | 0 |
| special_in_game | 6 | 2 | 3 | 1 | 4 | 1 |
| loading | 2 | 0 | 2 | 0 | 2 | 0 |
| special_setup | 3 | 0 | 3 | 0 | 3 | 0 |
| transition | 3 | 0 | 3 | 0 | 3 | 0 |
| 合计 | 23 | 11 | 11 | 1 | 21 | 1 |

loading→unknown仅计拒识及契约匹配，不是loading分类正确。special的6张包含3张受支持完整信息／结果与3张目标unknown的未支持视图：前者2正确、1拒识；后者2拒识符合契约、1误判普通局内。普通画面包括休整3张／战斗3张，各自正确；局外3张均正确。

| 契约失败 | 人工标注与预期 | 实际输出 |
| --- | --- | --- |
| I105 | 完整本局信息滚动到底部；special_in_game | unknown，reason=insufficient_supported_text；字段全unknown |
| I120 | 第二回合休整的不屈说明浮层，中央半透明覆盖且HUD／商店仍可见；unknown | ordinary_in_game，reason=stable_rest_text_anchors；并输出rest阶段 |

失败说明只对照采样时人工标注和已保存预测，没有据新图增加名称分支、选择阈值或修改视觉证据。I120说明当前浮层拒识未覆盖该条件；I105说明完整信息页滚动支持不足，暂不据此提出未经验证的实现补丁。

E001单独存于external-reference.json，不是兼容WGC归档、未入候选；runner的external_images_not_analyzed=0只反映索引内没有external_samples，不能解释为不存在额外参考。本报告单列外部参考1张已排除。

## 验收与覆盖限制

仅同一设备、1920×1200，两局新背景及同一入口流程；同局回合与邻帧相关，不是23个独立统计试验，也不证明历史开发从未见过相似背景。自然重连／网络异常、跨DPI／分辨率、关键控件任意局部遮挡、广泛开放未知仍未充分覆盖。I212有断线重连入口文字，不能充当自然重连等待实证。

03／05字段准确性不在本批验收内；普通画面分类成功不是资金、阶段或时间通过。I120因错误类别门控进入休整阶段提取，其rest结果不可作为适用画面的确认依据；资金本次仍unknown。此前高置信计时误读及资金缺口继续保留，不用旧值或数据库规则补齐。

02不关闭、既有验收勾选不改变；01／04／06原有有限结论不扩展。本次交付为真实有限独立评估的失败记录，下一步是否将本批退役用于开发须由用户决定。
