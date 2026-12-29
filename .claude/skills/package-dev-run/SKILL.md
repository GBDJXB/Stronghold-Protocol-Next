---
name: package-dev-run
description: 用一个 arkocr 开发数据包检验和改进识别器：全量识别与重放、独立标注、比对、修改后回归。适用于用户录了新的开发素材、要求“用某个包跑一遍识别器”、比对识别结果与画面，或修改识别器后检查哪些帧变了。验收包不走此流程。
---

# 开发数据包识别循环

入口是 `scripts/package_dev.py`，在当前 worktree 运行，读的是本分支的识别器和本分支的这份说明。识别器的输出格式或类别契约在某个分支上变了，就在同一分支上更新脚本和这份说明。

私有数据不进仓库：数据包在主工作区 `captures/arkocr-packages/`，开发/验收登记在主工作区 `.scratch/default-skin-fields/split.json`，标签和运行结果放在主工作区 `.scratch/<任务>/`。脚本默认按 `git rev-parse --git-common-dir` 找主工作区，任何 worktree 里都能直接运行。

## 0. 前提

- 数据包必须已在 `split.json` 登记。脚本拒绝未登记的包，也拒绝用 `--purpose development` 读验收包，退出码 2。被拒时停下来问用户这批素材的用途，不要改登记绕过检查。
- 验收包在代码冻结前不解压、不看图、不跑识别。脚本只能防止误跑，手动打开图片同样违反规则。
- 数据包要先解压到 `captures/arkocr-packages/extracted/`，并在 `received.json` 中有记录。已归档到移动硬盘的包要先接上硬盘，见 `docs/materials.md`。
- 用 `pwsh -File scripts/build.ps1` 构建本分支的 Release 版 `stronghold-capture.exe`，或者用 `--exe` 指定一个已有版本。要对比的每个版本都复制一份到任务目录，回归时需要两个固定的 exe。
- MAA 安装目录由用户提供，作为 `--maa-root` 传入。

## 1. 全量识别与重放

```
python -X utf8 scripts/package_dev.py analyze <包ID或12位key> --purpose development `
  --out <任务目录>/<exe名> --maa-root <MAA目录> --exe <exe> --sheets
```

- 每帧调用一次 `analyze-archive` 并保存状态记录，然后对全部记录运行 `replay-states`。
- 输出：`analysis/NNNNNN.json`（每帧原始输出）、`states/`、`replay.jsonl`、`frames.tsv`（每帧一行，前几列是 screen/reason/round/funds/stage/remaining_time）、`run.json`（exe 的 SHA256、运行脚本的 checkout 的 HEAD 和是否有未提交改动、退出码统计；exe 来自别处时，以 SHA256 为准，不能从 HEAD 推断代码版本）、`sheets/`（3×3 缩略图）。
- 中断后可以用同一命令续跑。输出目录里的结果来自另一个 exe 或另一个包时，脚本拒绝续用，换一个 `--out`。
- 退出码非 0，说明某帧的 `analyze-archive` 或重放失败，先看 `run.json` 和 `analysis/*.err`。

## 2. 独立标注（由模型执行）

派一个独立的标注 agent，只给它图片，不给识别结果：

- 输入：`sheets/`（只需要缩略图时，可以单独运行 `package_dev.py sheets <包> --purpose development --out <目录>`，不必先跑识别）、这份说明的标签格式、`docs/state-recognition-boundaries.md` 的类别契约，以及以往包的标签文件作为 screen 名词表。
- 要求：只看图，包括它自己从原图裁出的放大图。不读 `analysis/`、`frames.tsv`，也不读识别器源码。
- 普通休整的回合框和资金框，要用全分辨率裁图逐帧核对。
- 拿不准的帧照样给出 expected，并在 note 开头写 `?` 说明理由。契约没有覆盖的画面标为 `contract_gap`。
- 交付 `labels.tsv`，外加一份说明：计数、疑难帧、新出现的 screen 名。

标签格式是制表符分隔，`#` 开头为注释，每行一个连续帧区间：

```
package	frames	expected	screen	note	round	funds
d684bcdf29dd	15-19	ordinary_rest	rest		7	0
```

- expected 取值：`out_of_game`、`ordinary_rest`、`ordinary_combat`（含等待阶段和首领战）、`special:<special_view>`、`unknown`、`contract_gap`。
- round：画面上能看到回合数时填写。funds：只在普通休整帧填写，读不清时留空。

收到标签后，主会话抽查 `?` 帧和计数异常的区间。更正直接改在 `labels.tsv` 里，并在 note 中写明是谁更正、依据是什么。不在评分时临时修正。

## 3. 比对

```
python -X utf8 scripts/package_dev.py score --labels <labels.tsv> --run <任务目录>/<exe名> [--json <结果.json>]
```

- 标签必须恰好覆盖每一帧一次，否则拒绝评分。
- 输出：每个 expected 类别的 right/rejected/WRONG 计数，按（结果、期望、画面、实际、原因）分组的错误帧，以及普通局内帧上的字段分歧（回合、资金、休整与战斗阶段不符；普通休整读出了资金但标签为空，也算分歧）。
- `contract_gap` 只记录识别器给了什么，不算对错。这些帧怎么归类由用户决定，把帧号和画面描述交给用户。
- 汇报时 WRONG（误接受、误判）和 rejected（拒识）分开写。在开发包上的结果只能叫开发回代，不能称为准确率。

## 4. 修改后回归

修改识别器之后，用旧、新两个 exe 跑全部开发包，外加 WGC 旧存档：

```
python -X utf8 scripts/package_dev.py regress --exe-a <旧exe> --exe-b <新exe> --out <任务目录>/reg-<名> `
  --maa-root <MAA目录> --wgc-dataset <数据集目录> [--wgc-dataset ...]
```

- WGC 数据集目录是主工作区 `.scratch/state-recognition/samples/` 下各个带 `manifest.json` 的目录。
- 已解压的验收包会被跳过，并在输出里说明。出现未登记的包时，脚本拒绝运行。
- `summary.txt` 按变化类型分组：画面类别或原因变化、字段得到、丢失或改变、盟约层数变化、伤害占比变化。每一组都要能用本次修改解释；解释不了的变化当作回归处理。
- 输出逐字节不变的重构，仍用 `scripts/recognition-regression.ps1`。

## 检查脚本本身

改了 `package_dev.py` 后运行 `python -X utf8 -m unittest scripts/test_package_dev.py`。这些测试只用合成数据，不读取真实素材。
