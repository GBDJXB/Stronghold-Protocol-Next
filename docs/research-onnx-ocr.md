# ONNX 与本项目离线 OCR：复用、微调和训练预算

调研日期：2026-11-16（America/Los_Angeles）。外部资料按本次访问内容记录；`main` 文档会变化，执行实验时应再冻结具体版本。

## 结论

**本项目应先继续复用已有 OCR 权重，建立按文本字段统计的独立基线，再决定是否微调；现在没有从零训练通用中文 OCR 的依据。** 这是根据本地实现范围提出的工程判断，不是模型效果已验收的结论。

ONNX 提供模型图、算子与参数的交换表示，不提供一套现成 OCR 能力，也不能单凭 `.onnx` 文件获得训练流程；ONNX Runtime（ORT）才是本项目执行模型的运行时。OCR 能力来自具体识别模型、对应预处理、字典和解码方式。[ONNX 首页](https://onnx.ai/)、[ONNX IR 规范](https://onnx.ai/onnx/repo-docs/IR.html)、[ORT C API 入门](https://onnxruntime.ai/docs/get-started/with-c.html)

本地已经采用 Windows C++ → ORT C API → MAA 安装中的 PaddleOCR rec / PaddleCharOCR rec ONNX，处理归档图像的固定文本区域；不是从零建立 OCR 引擎。模型、字典和 DLL 由显式指定的可信安装提供，当前不复制分发；本次只读调研不运行模型、不查看截图或验证集、不训练、不修改代码。[本地范围](screen-analysis.md)、[第三方边界](third-party.md)

已有字段文档记录计时 32→33、39→56 两项高字符置信度误读，说明当前确有数字识别正确性问题，不能将 `recognized` 视为验收成功。ONNX 已经在现有路径中使用，因此仅“改用 ONNX”不能解决这些错误；需分别检查几何预处理、模型、拒识策略与独立验证。[核心字段的已知限制](core-field-recognition.md)

## 三条路线及成本边界

以下“建议预算”均为项目试验安排，不是官方样本门槛、收敛保证或报价。训练周期应同时区分机器训练时间和包含采集、标注、排错、导出、验证的人工作业周期。

| 路线 | 要做什么 | 训练素材与周期 | 主要成本 | 本项目适用性 |
| --- | --- | --- | --- | --- |
| 免训练复用 | 固定现有权重与字典，核对 ROI / 缩放 / 解码，测字段错误 | 训练样本为 0，训练时间为 0；仍须独立评估标注 | 标注、错误分析、CPU 推理、存储；本地推理无按调用 API 账单 | 首选；先判断故障来自 OCR 还是裁剪、布局、分类或解析 |
| 预训练识别器微调 | 在 Paddle 训练环境加载可训练 checkpoint，用本项目文本行训练，再导出 ONNX | 无统一小时数。旧版官方 rec 教程建议字典不变时至少 5,000 条识别样本；此为经验建议 | 标注、GPU/CPU 训练、环境与导出、独立复测；参数规模一般不会仅因微调明显缩小 | 确认存在稳定字体、特定字符或背景域差异，且调整输入契约仍不足时考虑 |
| 从零训练 | 自定字符集、网络、训练策略和数据合成；随机初始化训练 | 没有可迁移到所有 OCR 任务的固定样本数或训练小时；十数字专用任务与通用中文差别很大 | 数据覆盖与质量、更多实验、训练资源、字典及导出维护 | 当前不推荐通用中文路线；极窄数字任务可作为有独立验证的小实验 |

微调官方依据是 PaddleOCR v2.10.0 教程：**det 建议 500 张检测图，rec 字典不变建议至少 5,000 条识别样本；不能把 500 张误当成识别器训练要求。** 教程还建议贴近实际文本长度和分布、混入通用数据并控制学习率；它针对其文档版本的经验不能保证本游戏场景达到目标。更改字典通常需要更多数据。[PaddleOCR 官方微调指南 §2–3](https://www.paddleocr.ai/v2.10.0/en/ppocr/model_train/finetune.html)

MAA 提供的推理 ONNX 不应直接当作 Paddle 训练 checkpoint。可维护路线是选定有训练配置与预训练参数的同源模型，在训练框架中训练，再导出部署文件；若拿不到原模型训练资料，换用有完整训练资产的候选并重新适配。ORT 自身也有训练功能，但那是额外工具链，不意味着当前 C API 推理路径已经具备训练能力。[PaddleOCR 训练与导出](https://www.paddleocr.ai/main/en/version2.x/ppocr/model_train/recognition.html)、[ORT 文档中的训练入口](https://onnxruntime.ai/docs/get-started/with-c.html)

## 模型、运行时文件与内存

### 本机已有资产：比通用模型表更直接的基线

以下由主调研对话于本日对 `C:\Users\lexin\OneDrive\Desktop\MAA-v6.22` 使用 PowerShell `Get-Item` 的 `Length` 只读测量提供；没有运行 DLL 或模型。MiB = bytes / 1,048,576。表格只覆盖列出的文件，不代表 MAA 整个安装体积，也不代表未来可独立部署的完整依赖包。

| 本地文件（相对该 MAA 根目录） | bytes | MiB（约） |
| --- | ---: | ---: |
| `onnxruntime_maa.dll` | 25,096,704 | 23.9341 |
| `resource/PaddleOCR/rec/inference.onnx` | 21,224,756 | 20.2415 |
| `resource/PaddleOCR/rec/keys.txt` | 93,655 | 0.0893 |
| `resource/PaddleCharOCR/rec/inference.onnx` | 12,117,105 | 11.5558 |
| `resource/PaddleCharOCR/rec/keys.txt` | 282 | 0.0003 |
| **以上合计** | **58,532,502** | **55.82** |

因此，“现在需要多大的本地 OCR 资产”有一个可核查答案：这两个识别器、字典与该运行时共约 55.82 MiB；本项目现在引用用户已有安装，不能由此推出本项目已新增同等大小的分发包。其他依赖 DLL、应用代码、许可证、原始截图、分析输出须另计。[当前加载与分发边界](third-party.md)

### 官方模型表：用于选型参照，不能直接替换本机测量

本次官方表已有 PP-OCRv6，因此下面 v5 是较成熟的对照候选，**不是“最新版本”声明，也不是本地 MAA 模型的版本认定**。

| 官方识别模型 | 官方表的 Model Storage Size（MB） | 对本项目的含义 |
| --- | ---: | --- |
| PP-OCRv5_mobile_rec | 16 | 可作为小体积通用识别器候选 |
| PP-OCRv5_server_rec | 81 | 更大候选，不能据名称推断在游戏 UI 上更准 |
| PP-OCRv4_server_rec_doc | 182 | 文档侧增强模型，当前固定游戏 ROI 未必受益 |
| PP-OCRv6_tiny_rec / small_rec / medium_rec | 4.4 / 20.4 / 73.3 | 官方当前还有这些候选；本次不为其做适配或效果排序 |

以上是官方 PaddleOCR 模型存储表口径，不是本次下载并导出的 ONNX 文件实测；官方通用集准确率、T4 / Xeon 上的延迟也不是本游戏或本机性能承诺。转换、精度、图结构、附属文件及统计口径均须重新核对。[官方识别模型表及评测环境](https://www.paddleocr.ai/main/en/version3.x/module_usage/text_recognition.html)

文件体积需要分开统计：下载压缩包、解压后的训练 checkpoint、Paddle 推理模型、导出 ONNX 与 external-data 文件、字典，以及运行时 DLL。ONNX 参数可以保存在外部数据文件，不能只数主 `.onnx`。[ONNX External Data](https://onnx.ai/onnx/repo-docs/ExternalData.html)

**RAM / VRAM 没有在本次实测。** 工程上应按 DLL 与模型映射/副本、ORT session、优化或预打包权重、allocator/workspace、RGB 图像、输入 tensor 与输出 tensor 分别分析，不能用 55.82 MiB 推出峰值内存。动态宽度与并发 session 也会改变峰值；测量应记录启动前、session 创建后、warm-up 后及最大 ROI 推理时的进程私有内存/工作集，有 GPU 时另记显存。这里是测量建议，不是本项目已验证的内存预算。

运行时没有独立于平台、EP、版本和编译选项的固定大小；若未来确需瘦身，可按模型所用算子裁剪 ORT。官方 basic minimal build 有只接受 ORT 格式等限制，不能把最小版运行时数字直接套到现有 ONNX 加载流程。[ORT custom build](https://onnxruntime.ai/docs/build/custom.html)

## 样本数量：先确定标注单位和覆盖要求

本项目的默认单位应是**文本行 crop + 完整转写 + 原始截图/采集会话关联**，不是单张截图，也不是字符框。PaddleOCR 通用 rec 数据使用图像路径、制表符和文本标签，字典以 UTF-8 条目确定字符索引；检测器训练则需要文本区域几何标注，与识别转写不同。[PaddleOCR rec 数据格式与字典](https://www.paddleocr.ai/main/en/version2.x/ppocr/model_train/recognition.html)

工程建议的最小记录：`crop_id`、`frame_id`、原存档路径、ROI、采集会话、UI 版本/分辨率、字段名、转写、可读性、遮挡/截断状态、split、标注复核状态。数字应保存原始字符串（如 `00:09`、`10/35`），再另存语义值，避免丢掉分隔符或前导零。

建议分三层筹备，**都不是已经存在或必然足够的数据量**：

1. **免训练诊断试验：300–1,000 条真实文本行**，跨独立采集会话覆盖资金、计时、回合、短标签及长中文名称；其中应含失败、空白、模糊、遮挡和越界 crop。先查每个字段、每类错误是否反复出现。假设人工转写与复核平均每条 20–40 秒，则纯转写复核约 1.7–11.1 小时；采集、筛选与标注工具时间另计。
2. **微调准备：按至少约 5,000 条 rec 样本的官方经验规划一个起点**，先保持字典不变。若仅用于非常窄的数字字段，可以先用较小训练子集做学习曲线以决定是否继续；不得将小样本开发分数当作验收。若每条仍需 20–40 秒人工工作，5,000 条约 27.8–55.6 小时，未含独立测试与通用数据整理。
3. **从零路线：先限定任务再估量**。十数字加少量符号可设计字符平衡、组合长度和平滑/抗锯齿覆盖的合成实验；通用中文还涉及字符长尾、字体和组合分布，不能由“截图有几百张”得出足够训练。合成图片数量可很大，却不能替代独立真实截图验证。

第 2 项数量的外部依据仅限前述 [PaddleOCR 微调经验](https://www.paddleocr.ai/v2.10.0/en/ppocr/model_train/finetune.html)；300–1,000、标注秒数和工作量计算是本文提出的预算假设。

数据盘同样按假设预算：若每个 crop 文件为 20–100 KiB，5,000 条约占 97.7–488.3 MiB；这是算术情景，不是已测 PNG 大小。原始截图、标注清单、增强数据、训练 checkpoint、优化器状态、多个实验和独立验证另计；可以先在线生成增强而不保存每个变体，实际容量以样本和训练产物测量为准。

### 独立验证与防泄漏

沿用项目已经规定的开发/独立验证边界，不读取预留图像调参。[本地验证规则](screen-analysis.md)

- 先按完整采集会话、对局或场景组分 train / development / independent test，再裁切和增强；同帧多个 crop、相邻近重复帧及其增强后代必须在同一组。按 crop 随机拆分会产生过于乐观的结果。
- 独立测试既不能用于训练，也不能用于阈值、ROI、字典候选、量化校准或模型选择；开发验证可选模型，最终测试只用于冻结版本验收。测试结果一旦用于改进，受影响组须退役并补充新独立数据。
- 分别报告字符错误率 CER、整行完全匹配率、字段解析正确率、拒识率和错误接受率；对计时/资金等字段单列“高置信错误”。只有正确输出才计识别成功，`unknown` 单计拒识。
- 训练集覆盖 0–9 不等于覆盖所有金额和倒计时组合；完整文本行 OCR、语义解析和画面类别判断必须分别评价。静态合法名称候选可做解析约束，不能伪造截图中未识别的局面观测。[领域语义](../GLOSSARY.md)
- 使用冻结的模型、字典、预处理版本、runtime/EP、阈值和输出哈希记录实验。近重复数量不能当成独立样本规模；小测试集零错误不构成任意场景零风险保证。

这些是本项目实验设计建议，不是本次已执行的评估。

## 导出与兼容：ONNX 文件可加载不等于 OCR 可正确使用

PaddleOCR 官方提供 PaddleX 的 Paddle2ONNX 转换路径，转换工具可以选择 opset；文档说明低 opset 失败时可能自动提升，因此必须检查最终产物，不能只相信命令中的请求值。[官方获取 ONNX 模型说明](https://www.paddleocr.ai/main/en/version3.x/inference_deployment/others/obtaining_onnx_models.html)

本地 `src/neural_text.cpp` 经主对话只读核查，当前使用输入名 `x`、输出名 `fetch_name_0`、BGR / NCHW、H=48、动态宽度与 [-1,1] 归一化，并期待可进行 CTC 解码的概率输出。**新下载模型不保证直接替换**：应为每个模型固定如下契约后，才进入实现和验证。

| 检查项 | 必须确定的内容 | 失败时的工程处理 |
| --- | --- | --- |
| 输入 | 名称、dtype、NCHW/NHWC、RGB/BGR、高度、宽度是否动态、缩放/补边、归一化 | 显式适配；不通过强制拉伸掩盖宽高契约不符 |
| 输出 | 名称、`[N,T,C]` 或其他顺序、logits 还是概率、是否带 softmax、多输出分支 | 选择正确输出并使用对应解码；不把 logits 当置信度 |
| 字典 | 实际导出使用的精确顺序、空格、blank / 特殊 token、类别数 | 模型与字典成对冻结；不能只换 keys 或删非数字行 |
| CTC | 合并相邻重复预测与删除 blank 的规则；重复字符需要 blank 分隔 | 用重复数字、短串、长串与空串的参考结果核对 |
| 动态宽度 | 极短/长文本、最小/最大宽度、内部 reshape 与输出时间步、padding 语义 | 对实际宽度范围验证；动态输入声明不证明所有宽度可运行 |
| ORT/ONNX | IR、各 domain 的 opset、所需算子与 dtype、选定 EP 内核、C API 版本 | 固定兼容矩阵；加载失败明确报错，不静默改模型 |
| 数值一致性 | Paddle 参考输出 → ONNX CPU 输出 → 目标 EP 输出 | 在获准开发样本上比对字符串和关键字段，误差容限预先固定 |

CTC/字典依据见 [PaddleOCR 官方后处理源码](https://github.com/PaddlePaddle/PaddleOCR/blob/main/ppocr/postprocess/rec_postprocess.py)。IR 与 opset 是不同版本维度；ORT C API 24 是本地调用接口版本，**不意味着模型 opset=24**。运行时兼容检查须同时考虑算子实现和 EP；本次访问的通用兼容页表格未覆盖所有较新版本，不据此编造本地 1.29 的最大 IR/opset。[ONNX versioning](https://onnx.ai/onnx/repo-docs/Versioning.html)、[ORT compatibility](https://onnxruntime.ai/docs/reference/compatibility.html)、[本地版本边界](third-party.md)

字典缩成 0–9 会改变类别映射甚至输出层训练，不是“删几行文件就把通用模型变成数字模型”。若保留全模型、推理后只接受完整数字/分隔符语法，则可做保守解析；不得在 logits 上只保留数字再重新归一化，把字母和噪声强行变成高置信数字。这是本项目正确性要求，与当前资金识别边界一致。[本地资金识别约束](screen-analysis.md)

## CPU、GPU 与量化

| 方案 | 官方事实 | 本项目建议与代价 |
| --- | --- | --- |
| CPU FP32 | ORT 有原生 C/C++ 使用路径 | 继续作为正确性基线；固定线程、记录 cold start 与 warm latency；少量 ROI 时先测量再决定加 GPU |
| CUDA EP | 需匹配官方规定的 CUDA/cuDNN 依赖，cuDNN 主版本不能任意混用 | 仅在批量离线处理或 CPU 时延确实超预算时比较；须另计依赖包、初始化、传输与显存，并观察与游戏 GPU 争用 |
| DirectML EP | Windows 可用；已知形状可获得额外优化，自由维度可通过覆盖等方式固定 | 本项目动态文本宽度应考虑宽度分桶或对应 session；额外维护与数值复测成本须计入 |
| INT8 | ORT 支持动态量化与静态量化；静态量化需校准数据，动态量化有运行时计算开销 | 不需重训练即可尝试 PTQ，但校准只用训练/开发数据；验收包括易混数字与高置信错误 |
| FP16 | 官方指出可降低模型体积、在部分 GPU 加速，也可能损失准确率 | 不默认比 CPU FP32 快；保持输入输出和不支持算子的精度契约，另测效果 |

对应一手资料：[ORT C 使用](https://onnxruntime.ai/docs/get-started/with-c.html)、[CUDA EP 依赖](https://onnxruntime.ai/docs/execution-providers/CUDA-ExecutionProvider.html)、[DirectML 形状优化](https://onnxruntime.ai/docs/execution-providers/DirectML-ExecutionProvider.html)、[ORT 量化](https://onnxruntime.ai/docs/performance/model-optimizations/quantization.html)、[FP16 转换](https://onnxruntime.ai/docs/performance/model-optimizations/float16.html)。表格右列是工程建议，未在本次实验。

工程估算：若所有权重由 FP32 变 INT8，纯权重字节理论上为原来的约 1/4，FP16 约 1/2；这不是整个模型文件、运行时包或 RAM 会按同样比例缩小的承诺。图和元数据、未量化算子、scale/zero-point、转换与 workspace 都要计入。量化速度取决于硬件指令和实际算子，不能把文件更小等同于更快。[量化表示及性能注意](https://onnxruntime.ai/docs/performance/model-optimizations/quantization.html)

当前本地模型的 CTC 字符均值不是校准后的字段正确概率；更换模型或量化后，即使数值仍达到 0.95，也不能沿用原阈值的统计解释。[本地置信度定义](screen-analysis.md)

## 训练时长与花费：用试跑估计，不承诺统一小时数

建议先在拟使用的训练机器和冻结配置上跑短试验，记录稳定阶段训练吞吐与验证/保存耗时。批大小、文本宽度分布、增强、数据读取和硬件都会影响结果。Paddle 官方有独立训练、评估、导出步骤，没有一个适用于本项目所有数据和硬件的固定完成时长。[官方训练流程](https://www.paddleocr.ai/main/en/version2.x/ppocr/model_train/recognition.html)

对固定数据采样策略，可使用以下**预算模型**：

```text
steps_per_epoch ≈ ceil(N_effective / B_global)
T_train_seconds ≈ E × steps_per_epoch × seconds_per_step
T_total ≈ T_setup + T_train + K_eval × T_eval + K_save × T_save + T_export + T_check

或：T_train_seconds ≈ E × N_effective / measured_samples_per_second
```

`N_effective` 是每 epoch 实际采样量，若混入通用数据、重采样或指定迭代步数，应按实际 loader 计算；`B_global` 是总 batch，不能同时把多卡吞吐和卡数重复乘入。若采用变宽分桶，测量应覆盖预期宽度分布；重试和多组超参数的总预算还需累加各次训练。

**纯演算例，不是实测：** 假定有效训练行 5,000、global batch=64、训练 50 epochs、平均每步 0.20 秒，则每 epoch 约 79 步，共 3,950 步，纯训练约 790 秒，即 13.2 分钟；若同配置实际每步 2 秒，则约 2.19 小时。两者都未含环境准备、数据读取瓶颈、验证、保存和导出，更不保证 50 epochs 足以收敛。若混入大量通用数据，实际训练时间会按有效采样量重新计算。

资金成本可按下式由用户自己的资源和报价代入，不在本次发起租赁或付费调用：

```text
本地增量电费 ≈ 平均增量功率(kW) × 运行小时 × 电价(每kWh)
云算力费 ≈ 实例小时单价 × 计费小时 + 存储/快照/传出费用
总项目成本 ≈ 算力费用 + 标注复核工时 × 人工时价 + 工程维护成本
```

例如，仅假设增量功率 0.25 kW、电价 0.30 货币单位/kWh、训练 2 小时，则电量 0.5 kWh、电费 0.15；这些是计算输入示例，不是本地硬件功耗、电价或服务报价。已有电脑免训练路线无需购买训练 GPU，但仍有电力、存储与人工成本。

建议分阶段安排 **1–3 个工作日的人工作业窗口用于数据规范、基线和错误归因；微调环境与导出另留 1–3 日排错窗口**。这是可缩减或延长的项目排期预留，不是任务完成承诺；若独立素材尚未获准采集、标注不足或兼容性失败，日历时间不能确定。

## 许可与费用边界

- ONNX 项目代码采用 Apache-2.0；ORT 采用 MIT；PaddleOCR 仓库代码采用 Apache-2.0。这些许可证允许相应范围的使用并附带通知等条件，不能替代对具体模型、数据、字体和再分发组件的核查。[ONNX LICENSE](https://github.com/onnx/onnx/blob/main/LICENSE)、[ORT LICENSE](https://github.com/microsoft/onnxruntime/blob/main/LICENSE)、[PaddleOCR LICENSE](https://github.com/PaddlePaddle/PaddleOCR/blob/main/LICENSE)
- 纯本地 ORT 推理不是远程 API 调用，不存在由 ONNX 格式收取的逐请求费用；开源软件许可不等于训练、电力和工程成本为零。若另外选择商业 OCR、云 GPU 或托管服务，应另查当时合同与价格；本次没有调用此类服务。
- 当前读取可信 MAA 安装，不重新打包其模型和运行时。日后独立分发前，应记录每个模型权重的下载地址、版本、哈希、适用许可，以及运行时依赖/NOTICE；不能从 PaddleOCR 源码许可推导 MAA 中每份权重都可任意分发。[项目第三方来源与依赖](third-party.md)
- 合成训练数据若使用游戏截图或第三方字体，仍需核查相应资产用途与分发范围；本报告不作其授权已满足的结论。

## 下一步可执行流程（尚未实施）

1. **冻结基线**：记录当前模型/字典 SHA256、DLL 版本、API、CPU 线程、ROI 和解码版本；先保存本报告的文件体积口径，不改已实现识别行为。
2. **由用户决定独立采集/测试**：说明需要多会话真实 crop、自然不可读例和危险错误负例；沿用单独测试对话，不由研究对话读取预留图像。
3. **先做字段基线与错误归因**：同一冻结开发组上区分 crop 截断、预处理失配、识别错误、解析错误、分类/布局错误。只对识别错误评估微调收益。
4. **做候选兼容检查**：免训练比较一个官方小识别器时，先拿同源预处理、字典和参考解码；核对输入输出、动态宽、IR/opset 和 EP，不直接覆盖 MAA 模型。
5. **若要微调**：在独立训练环境冻结 PaddleOCR/Paddle/Paddle2ONNX 版本，先保持字典；用开发组小规模跑通训练→导出→CPU ORT→C++ 的全链；记录吞吐后按公式决定实验上限。不得在正式独立测试上挑学习率或 epoch。
6. **再考虑性能优化**：CPU 基线达不到明确时延/吞吐目标时才比较量化或 GPU；同时统计文件大小、cold/warm 延迟、峰值内存及字段错误，优化结果通过独立数据再考虑接入。
7. **验收交付**：报告冻结版本的每字段正确、拒识、错误接受数及来源；保留原图和裁剪关联。研究结论、开发回代、独立验收分别记录，不用 OCR 单项结果宣称画面分类或策略执行完成。

本次完成的是资料核验与预算设计。未训练、未运行模型、未测 RAM/吞吐、未访问任何截图或验证像素，未作识别准确率承诺。
