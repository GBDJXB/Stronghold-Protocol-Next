# 划动工具初步设计

本文定义首版划动的数据形状、公共接口和执行语义。划动指在目标游戏窗口客户区内按下左键、沿一条直线移动、再释放的单指手势。它建立在[点击工具](click-tool.md)和 [ADR 0001](adr/0001-state-validated-clicks.md) 的已确认状态准入之上；本文未改写的准入、观测、超时、恢复和日志规则一律沿用点击工具。公共类型和 `ClickWorkflow::swipe()` 在 `include/stronghold/click.hpp` 中，前台 `SendInput` 适配器在 `include/stronghold/native_input.hpp` 中。只有测试探针 `stronghold-probe.exe` 会调用原生适配器，HUD 盟约栏划动已由它完成[实机验收](swipe-live-test.md#实机结果)；`stronghold-capture.exe` 仍不发送游戏输入。领域术语见[词汇表](../GLOSSARY.md)。

## 用途与范围

首个用途是横向划动顶部 HUD 的盟约栏。可用盟约过多时，单帧只能看到其中一部分，划不到的盟约在该帧里是「未观测」（见[状态识别边界](state-recognition-boundaries.md)盟约层数一节）。划动只改变可见内容，不改变状态 ID。对应的样本需求是「HUD 被划动后的画面」，休整和战斗各需一组。

首版只做单指、左键、单段直线、线性匀速。以下不做：多指、右键、滚轮、折线、缓动、MAA 的 extra 补偿段、划动途中暂停。MAA 在卫戍协议中的其他划动用途（策略列表滚动、从备战席拖干员、拖到出售区、设置朝向）只作为后续参考，见「MAA 依据」，不进入首版可执行集合。

## 数据形状

| 类型 | 角色 | 说明 |
| --- | --- | --- |
| `SwipeTransition` | 可信定义 | `id`、`source_state`、`safe_region`、`path`、`effect`。没有付费类型，付费划动无法表示。 |
| `SwipePath` | 可信定义 | `start`、`end`（客户区物理像素）和 `travel`（移动时长）。每条转移给定唯一、有方向的路径。 |
| `SwipeEffect` | 可信定义 | 二选一：`EnterState{target_state}` 要求换到目标状态；`ShiftView{from, to}` 要求状态不变，视图位置从 `from` 移到 `to`。 |
| `ViewPositionId` | 识别结果 | 同一状态下可滚动视图的离散位置，例如盟约栏首个完整可见的盟约槽位。只做相等比较。 |
| `SwipeRequest` | 请求 | 沿用 `ClickRequest` 的请求 ID、目标窗口、状态 ID 与版本、转移 ID。`press_by_100ns` 是 `ClickClock` 域的最晚按下时间，默认不限。不含坐标、移动时序或成功条件。 |
| `SwipeStep` | 派生数据 | `plan_swipe(path, step)` 的纯函数结果：相对按下时刻的移动点序列，末点恰为 `path.end`。 |
| `SwipeSubmission` | 准入记录 | 准入后不可变，包含复验后的窗口快照、请求 ID、转移副本、适配器步距和请求的 `press_by_100ns`。每次 `press`、`move`、`release` 收到同一个对象。 |
| `InputReport` | 适配器结果 | `applied`、`not_applied`（确定未插入）或 `unknown`（可能已插入），附静态诊断码。 |
| `SwipeTrace` | 事件 | 写入 `ClickEvent::swipe`：转移 ID、计划/送达/跳过的移动数、最后送达点、按下和释放结果、基线与观测到的视图位置、中断码。 |
| `SwipeResult` | 结果 | 与 `ClickResult` 同构，`workflow_event` 语义相同。 |

`ConfirmedClickState` 尾部新增默认为空的 `swipe_transitions` 和可缺失的 `view_position`。它们和点击转移、network 边一样来自同一帧的可信识别与转移定义。视图位置未知时为空，不能推定为任何一端；视图位置或可执行定义变化都须更新状态版本。

策略只选择转移，路径和移动时长由可信定义给出，步距由输入适配器给出。原因与点击相同：输入形态由中间层与执行层共用的定义约束；若策略能传入时长，一次极短的划动可能被游戏判为点击。步距属于输入方法：MAA 对合成触控单独使用 13 ms 步距，因为该方法每次移动要等一帧注入提交 [M7][F7]。

## 公共接口与复用边界

划动并入 `ClickWorkflow`，成为与 `click()` 并列的 `swipe(const SwipeRequest&)`，不另建 `SwipeWorkflow`。点击和划动作用于同一窗口，必须互斥；两套 workflow 会各自持有已确认状态和待确认记录，一个划动按住鼠标时另一套仍会准入点击。

| 部分 | 处理 | 原因 |
| --- | --- | --- |
| 互斥区、阶段机、待确认、截止时间、`observe()`、`poll()`、`resume()`、`status()` | 共享 | 一处权威，不复制。 |
| 已确认状态、状态版本、窗口复验、急停、输入故障锁存、已结算 ID 集合 | 共享 | 同上。 |
| 转移 ID | 与 `transitions` 共用一个命名空间 | 准入时拒绝两个列表中重复的 ID。`click()` 选中划动转移返回 `transition_requires_swipe`，`swipe()` 选中点击转移返回 `transition_requires_click`。 |
| `ClickInput::inspect_target()` | 复用 | 复验语义相同。原生适配器同时实现两个接口。 |
| `ClickInput::press/release` | 划动使用 `SwipeInput` | 两个接口共用 `InputReport`。划动还需要移动、节拍等待和独立的提交参数。 |
| `ClickEvent` | 扩展：可选 `SwipeTrace swipe` | 待确认、超时和暂停事件继续用 `ClickEvent` 交付，`observe()` 与 `poll()` 返回类型不变。 |
| `ClickPauseReason` | 扩展：`input_interrupted` | 划动中途中断，见「失败与取消」。 |
| 构造函数 | 新增带 `SwipeInput&` 的重载 | 未注入时 `swipe()` 返回 `swipe_unavailable`，现有调用方不变。 |

```cpp
class SwipeInput {
public:
    virtual ~SwipeInput() = default;
    virtual ClickMonotonicTime step_100ns() const noexcept = 0;
    virtual InputReport press(const SwipeSubmission&) noexcept = 0;
    virtual InputReport move(const SwipeSubmission&, ClientPoint point) noexcept = 0;
    virtual InputReport release(const SwipeSubmission&) noexcept = 0;
    virtual SwipeWait wait_until(ClickMonotonicTime deadline_100ns,
                                 const std::atomic_bool& stop) noexcept = 0;
};
```

适配器以返回值而不是异常报告结果：清理路径不能被异常打断，而且「可能已按下」必须与「确定未按下」区分。节拍等待也放在适配器上：原生实现用高分辨率可等待计时器 [W5]，测试替身推进假时钟，全部时序测试不依赖真实时间。`wait_until` 在急停置位后约 1 ms 内返回 `stopped`，因此停留期间的急停同样及时生效。

## 准入

`swipe()` 在同一互斥区内按 `click()` 的顺序完成准入：结算旧截止时间，再核对执行中、故障锁存、急停、请求 ID、阶段、已确认状态、窗口来源、状态 ID 与版本。之后：

1. 在当前状态的 `swipe_transitions` 中找唯一匹配的转移，`source_state` 须为当前状态。
2. 路径：`start != end`；`travel` 在 20–500 ms 内。读取适配器的 `step_100ns()`，须在 2–20 ms 内，并冻结进 `SwipeSubmission`，整次手势不变。计划步数因此不超过 250。
3. `safe_region` 非空且完全位于当前客户区；`start` 与 `end` 都在其半开区间内；它不得与当前状态任何 `paid` 点击转移的允许区域相交。矩形是凸的，线性插值不会离开它，所以任何采样点、两步之间的轨迹和任何中途释放点都在区内，不依赖逐点检查。代价是拒绝一部分实际可走的路径。
4. 效果：`EnterState` 的目标非空且不同于源状态；`ShiftView` 的 `from != to`，且当前 `view_position` 须等于 `from`。视图位置未知时拒绝（`view_position_unavailable`）。
5. 请求 ID 一经准入（`admitted == true`），无论结果如何都进入已结算集合，不能重放。

全部通过后在同一锁内进入 `executing`，释放互斥区。之后在锁外调用 `inspect_target()` 复验窗口，规则与点击相同，再读一次急停。任一失败都不按下，`admitted` 为 `false`。

`safe_region` 的含义是「在区内按下、按住、任意位置松手都无害」，包括按下后未移动即松手、退化为单击的情况。它由定义作者正向声明，不是「避开付费区」的反向推导。定义作者还须保证它不覆盖「协议数据库」入口。没有可信安全区的划动不提供转移。

## 时序

| 参数 | 首版值 | 依据与取舍 |
| --- | --- | --- |
| 按下后停留 | 50 ms | MaaCore `TouchHoldMs` [M6]，使游戏先识别按下。 |
| 移动时长 | HUD 缺省 200 ms，定义可选 20–500 ms | MaaCore 缺省 200 ms [M10]；上限限制意外长按。 |
| 步距 | 由适配器声明，限 2–20 ms；`N = ceil(travel / step)`。`SendInput` 提议 10 ms（缺省 20 步），合成触控 13 ms（缺省 16 步） | MaaCore 通常用 2 ms [M6]，合成触控用 13 ms 以对齐约 12 ms 的注入提交 [M7][F7]；Framework 的触点手势用 10 ms 线性插值 [F6]。`SendInput` 取 10 ms，给每步的适配器复验留时间。 |
| 插值 | 线性，逐轴 64 位加权后就近取整，末步直接取 `end` | 首版不做缓动。 |
| 终点停留 | 末次移动送达后 20 ms，再释放 | 待实测，给游戏采样终点留时间。不同于 MaaCore 抬起后的 50 ms 等待。 |
| 迟到预算 | 某一步迟于计划 50 ms 以上即中断 | 防止进程卡顿时按住时长失控。 |

以按下送达时刻加 50 ms 为 t₀，第 i 步（1…N）在 `t₀ + min(i × step, travel)` 送达。10 ms 步距下的缺省计划为：60 ms 首次移动，250 ms 到达终点，270 ms 释放。早醒时重新等待；迟到但在预算内时，只发送最新到期的点，跳过的步数计入 `SwipeTrace`，不连发补步。迟于预算按中断处理。这是软件预算，调度挂起或阻塞中的系统调用没有硬实时上界。

MaaCore 是先发送本步移动、再等待到下一步绝对节拍 [M9]；本设计先等到本步时刻再发送。两者步间节奏相同，差别在于第一次移动相对按下的时刻。

## 执行与释放保证

执行在互斥区外进行，阶段保持 `executing`。`status()`、`poll()` 和急停查询不被阻塞；并发的 `click()`、`swipe()` 返回 `click_busy`，执行中的观测不能替换状态。

```text
press                                  // not_applied → 回 idle；unknown → 释放后锁存 input_fault
wait_until(t0)
for step in plan:
    wait_until(step.at)                // stopped / failed / 迟到超预算 → 中断
    move(step.point)                   // not_applied / unknown → 中断
wait_until(last + 20 ms)               // stopped / failed → 中断
release                                // 非 applied → 锁存 input_fault
```

- **唯一释放**：`press` 报告 `applied` 或 `unknown` 后，workflow 在所有路径上恰好调用一次 `release`，包括急停、移动失败、窗口变化和迟到。释放责任由单一执行线程持有，用不分配内存的作用域守卫实现，先标记「已尝试」再调用，绝不重发。
- **释放不做检查**：`release` 只发一次不带移动的抬起，不复验窗口、不核对光标、不重定向到其他窗口，窗口已销毁也照常发送。常规校验失败不能导致跳过抬起。系统级抬起会在当前光标处结束拖动；能保证的只有释放尝试次数，无法回滚游戏侧的效果。
- **急停**：急停由外部锁存，workflow 只读不清除。每次等待返回后、每次移动前读取；触发后不再移动，立即释放。不先移回起点再释放：那是一次额外的大跨度移动，与急停「停止产生新效果」的目的相反。
- **故障锁存**：`release` 未报告 `applied`，或 `press` 报告 `unknown`，都设置 `input_fault`。点击使用相同的锁存条件。任何恢复都不能清除故障。
- **不自动恢复**：中途中断进入 `paused/input_interrupted`。与 `observation_timeout`、`unexpected_state` 一样，只能经 `resume()` 和注入的 `ClickResumeAuthority` 恢复，再以新帧解锁；急停仍锁存或故障已锁存时拒绝恢复。观测、点击、划动和策略代码都不调用该授权边界。恢复只重建局面，不重放手势。
- **不屏蔽用户输入**：不调用 `BlockInput`。MAA 的 WithCursorPos 方法会在手势期间屏蔽输入 [F2][F4]，可能连急停热键一起挡住。不抢前台，结束后也不把光标移回原位。

### 原生适配器要求

划动适配器与点击适配器使用同一种输入方法，不自动切换后端或重试。候选有两种：前台 `SendInput` 和 MAA AnchoredTouch 式的合成触控。普通窗口消息能否被客户端消费未经验证，不作为候选。两种方法的 workflow 契约完全相同，差别只在适配器内部，最终由实机测试选定。首版先实现 `SendInput`：它没有后台线程和辅助窗口，最容易证明唯一释放。

两者的取舍：

| | 前台 `SendInput` | 合成触控 |
| --- | --- | --- |
| 真实光标 | 被占用；用户动鼠标会改变落点，只能检测后中断 | 不移动；用户的鼠标不影响触点位置 |
| 前台 | 必须 | 不要求，但目标点不得被遮挡 |
| 释放证据 | `LEFTUP` 的插入数 | 须等操作触点和锚点触点都在已提交帧中抬起；失败帧会在下一帧重试，单帧等待不能证明某个位置已经提交 |
| 进程崩溃 | 系统级左键可能保持按下 | MAA 注释称约 400 ms 不提交新帧系统即回收触点，未验证 |
| 附加副作用 | 无 | 屏幕角落的锚点窗口；手势后指针可能停在锚点处 |
| 系统要求 | 无 | Windows 10 1809 及以上 |

#### 前台 `SendInput`

- 每次调用只插入一个事件，并检查返回的插入数。返回值只表示插入了几条；UIPI 拦截时不单独报告原因 [W1]。返回 0 报告 `not_applied`；调用异常或结果无法判定时报告 `unknown`。
- 坐标先按正确的 DPI 换算到屏幕，再用 `MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK` 按虚拟桌面原点和尺寸做 64 位归一化，支持负原点 [W2]。不加 `VIRTUALDESK` 时绝对坐标只映射主屏；MAA 的 Seize 方法就是按主屏归一化 [F5]。虚拟桌面取所有显示器矩形的并集，不用 `GetSystemMetrics(SM_*VIRTUALSCREEN)`：该函数不感知 DPI，per-monitor 线程不应使用 [W3]。每轴取 `ceil(p × 65536 / n)`；文档未规定系统反向换算的取整方式，此式在 `n < 32768` 时对向下取整和四舍五入都回到像素 `p`，实际落点由下述光标核对确认。
- `press` 之前：要求目标窗口在前台；拒绝左键已处于按下状态或系统交换了左右键的环境；单独把光标移到起点并确认到位（最多 50 ms），再插入 `LEFTDOWN`。等待到位期间窗口、前台或按键状态可能变化，所以到位后重新做上述检查再按下。复验后若已超过 `press_by_100ns`，返回 `not_applied`（`press_expired`）。左键状态用 `GetAsyncKeyState(VK_LBUTTON)`，它读物理按键，交换左右键须另查 `SM_SWAPBUTTON` [W4]。
- `move` 之前：核对窗口身份、客户区几何、可用性和前台，并确认当前光标与上一次送达位置一致（容差 2 px）。`SendInput` 是异步的，所以这项核对放在下一步之前，而不是插入之后立即读取。任一不符报告 `not_applied`，诊断码为 `window_changed`、`focus_lost` 或 `pointer_conflict`。光标不一致说明用户在划动期间动了鼠标。完整的用户输入避让机制仍按点击工具的约定留待后续设计。
- `release`：只插入 `LEFTUP`，不带移动标志。
- 急停：适配器只读急停标志，在每次插入移动或 `LEFTDOWN` 之前和等待光标到位的每一轮读取，置位时报告 `not_applied`（`emergency_stop`）；`LEFTUP` 之前不读，释放照常发送。workflow 的急停检查仍然有效，适配器内的检查缩短复验耗时造成的空档。
- 点击适配器直接报告按下结果。若结果为 `unknown`，点击 workflow 负责尝试一次松键并锁存故障。
- 所有 Win32 调用集中在 `src/native_input_win32.cpp` 的 `MouseOs` 实现中；离线测试替换为假实现，不插入真实输入。

#### 合成触控

参考 MaaFramework 的 AnchoredTouch [F7]：用 `CreateSyntheticPointerDevice` 和 `InjectSyntheticPointerInput` 注入触控，目标窗口收到 `WM_POINTER` 消息。一组触控的第一个触点会被提升为鼠标事件，所以先在屏幕角落的锚点窗口按住第一个触点，真正的操作点作为第二个触点注入。后台线程约每 12 ms 提交一帧，以维持触点。若采用，适配器须满足：

- **不借用游戏窗口**：MAA 在目标点被遮挡时把游戏窗口置顶、压到 alpha 1，手势后还原。本项目在按下前已由 `require_usable` 拒绝遮挡；借窗会让后续确认帧的不透明检查失败，还原失败还会破坏之后的所有截图检查。遮挡时 `press` 报告 `not_applied`（`target_occluded`）。
- **锚点只在按下到释放之间存在**，且不得与游戏客户区相交。MAA 让它在空闲后保留最长 60 秒；游戏铺满虚拟桌面时，常驻的置顶锚点可能使本项目的可见性检查判为遮挡（源码推断，未实测）。
- **等待有短超时**：每次等待提交不超过 100 ms，而不是 MAA 的 2 秒，使急停延迟保持在一个步距加一次调用之内。
- **结果须有提交证据**：`move` 只有在该位置所在的帧确认提交后才报告 `applied`，否则报告 `unknown`。`release` 只有在操作触点和锚点都已在提交帧中抬起后才报告 `applied`；超时则停止注入、报告 `unknown`，由 workflow 锁存 `input_fault`。
- 光标核对不适用于合成触控。

## 失败与取消

| 时机 | 结果码 | `admitted` / `submitted` | 后续阶段 |
| --- | --- | --- | --- |
| 准入、复验或按下前急停 | 与点击相同的拒绝码 | `false` / `false` | 保持原阶段 |
| `press` 报告 `not_applied` | `swipe_press_failed` | `true` / `false` | `idle`，无移动、无释放 |
| `press` 报告 `unknown` | `swipe_press_unknown` | `true` / `false` | 尝试释放一次，`paused/input_fault` |
| 按住期间急停（含停留） | `emergency_stop_during_swipe` | `true` / `false` | 释放后 `paused/input_interrupted` |
| `move` 未送达、窗口变化、光标冲突、等待失败、迟到超预算 | `swipe_interrupted`，`SwipeTrace.interrupt_code` 记录原因 | `true` / `false` | 释放后 `paused/input_interrupted` |
| `release` 非 `applied` | `swipe_release_failed` | `true` / `false` | `paused/input_fault`，永久锁存 |
| 全部移动和释放送达 | `ok` | `true` / `true` | `pending_confirmation`，5 秒计时 |
| 释放送达后才读到急停 | `emergency_stop_after_swipe` | `true` / `true` | `pending_confirmation`，`status()` 报告停止信号，与点击一致 |
| 释放送达后记录提交时间失败（时钟抛出） | `swipe_bookkeeping_failed` | `true` / `true` | `paused/input_interrupted`，不重发 |

中途中断不进入待确认：手势没有按计划完成，游戏可能已经部分响应，预期效果不会出现，等待 5 秒只会以超时告终。直接暂停，由 operator 查看新帧后显式恢复。`SwipeTrace` 记录送达了哪些移动和最后送达点，用于复核游戏实际收到了什么。

## 结果确认

`submitted` 只说明输入序列已送达。计时从 `release` 送达后记录的提交时间开始，长度沿用 `kClickConfirmationTimeout100ns`。只有采集时间严格晚于提交时间和上一有效采集时间、且不晚于当前时刻的帧可以确认。窗口来源、游戏身份、可用性、加载帧和 network 规则全部沿用点击。

有效帧按以下顺序结算：

| 观测 | `EnterState` | `ShiftView{from, to}` |
| --- | --- | --- |
| 普通底部加载 | 保持待确认 | 保持待确认 |
| 非加载帧且状态 ID 为空 | 拒绝（`observation_state_invalid`），保持待确认，不推进最近采集时间 | 同左 |
| 源状态 | 保持待确认 | `view_position == to`：确认。`== from` 或为空：保持待确认。其他已知位置：暂停，`unexpected_state` |
| 目标状态 | 确认 | — |
| 准入快照中精确的 `source → observed` network 边 | 交给状态机 | 交给状态机 |
| 其他状态 | 暂停，`unexpected_state` | 暂停，`unexpected_state` |

`ShiftView` 的分支必须在点击「原状态 → 保持等待」的提前返回（[click.cpp](../src/click.cpp#L661-L669)）之前判定，否则滚动的状态 ID 不变，必然等到超时。确认只看准入时冻结的效果，等待中的帧不能改写目标。状态版本变化不能作为确认依据，因为它可能只来自金币等无关字段。

已滚到末端时，划动不会改变可见内容，最终会超时暂停。因此识别层和中间层只在视图还能向该方向移动时提供对应的 `ShiftView` 转移，这与 MAA 在滑块到底时停止翻页一致 [M15]。滚到末端不是失败，而是这条转移不应出现在可执行集合里。

HUD 盟约栏的视图位置和转移见下一节。

## HUD 盟约栏的视图位置与划动转移

状态：单帧识别、合成和转移定义已实现（识别器 v12），[发布前提](#发布前提)已满足（用户 2026-12-24 验收）。`confirmed_state()` 会提供这些转移，目前只有测试探针使用。识别规则的依据为 2026-12-12 和 2026-12-13 的六个开发数据包，均为玩家手动划动、1 秒采样：

| 包 | 内容 |
| --- | --- |
| A `0dd21601997e` | 2560×1440，2 个盟约，不溢出 |
| B `65800d6cea37`、C `d5011d7abf66` | 2560×1440，8 个盟约，休整 |
| D `2475f63fa267` | 2560×1440，8 个盟约，休整与战斗 |
| E `7fd29d4cf742` | 2560×1440，9 个盟约，休整 |
| F `a80d82953f4b` | 1920×1200（16:10），9 个盟约，休整 |

逐帧量测在主工作区 `.scratch/swipe-live-test/findings.md`，样本不入库。

### 已决定

- 误开盟约详情浮层视为无害（2026-12-12 用户决定）。浮层不是付费操作，点界面外即可关闭。因此安全区可以覆盖盟约图标，不必只取图标间隙。
- 盟约栏内没有「点了不触发任何浮层」的位置：相邻盟约的点击范围互相衔接，图标之间的空隙也属于某个盟约（2026-12-13 用户实测，推测是为手机端放大的点击区域）。所以划动退化为单击时一定会打开某个盟约的详情浮层。
- 划动退化为单击而打开浮层时，不为浮层增加 network 边，也不自动关闭浮层。浮层画面若映射为非空且不同于源状态的状态 ID，结果确认立即按「其他状态」暂停；若映射为空，该帧被拒绝（`observation_state_invalid`），继续等待直到超时暂停。两种情况都由点击工具已有的人工恢复流程处理。

### 实测几何

以下为 1920×1080 基准坐标，按 `s = min(W/1920, H/1080)` 换算。2560×1440 与 1920×1200 归一后一致，在 1 px 内；休整与战斗相同。

| 项目 | 值 |
| --- | --- |
| 可见区 | 左右两侧各有约 10 像素的渐隐带，弱弧可见范围约 x ∈ [510, 1410]，半强度边约在 515 和 1404 |
| 图标圆环 | y ∈ [94, 170)，直径约 76，相邻中心间距 120 |
| 左端 | 首个圆环中心 x = 570 |
| 右端 | 末个圆环中心 x = 1350；右端偏移 `o_end = −((n − 1) × 120 − 780)`，n = 8 时为 −60，n = 9 时为 −180（E、F 实测） |
| 端点处的可见容量 | 7 个完整圆环加对侧约半个：左端时第 8 个圆环中心在 1410，右端时倒数第 8 个在 510 |
| 固定锚点 | 顶部回合框（「回合 N」白底约 [719, 771) × [36, 63)），六包清晰帧内横移均为 0；D 帧 6–7、F 帧 17–20 为模糊或过渡帧 |
| 停靠 | 纵向上停靠（E 与 F 吻合）；横向在 16:9 和 16:10 下视觉居中，但这两种比例的横向剩余都是 0，宽于 16:9 时的横向停靠未测 |
| 越界 | 拖过端点后内容继续随拖动移动，松手后回到端点；按住不动时越界位置可连续多帧不变（B 12–15、C 18–20、E 18–19、F 32–33） |
| 顺序 | 同一回合内的休整阶段顺序不变；开战时首两个图标可能交换（D 帧 8→9）；回合之间成员和顺序都会变化（第 5 回合与第 7 回合不同） |

### 周期性：几何只能判断对齐方式，不能判断绝对端点

圆环等距排列，偏移相差 120 的两种位置，完整圆环的中心完全相同（F 帧 29 与 40）。比如在左端（o = 0）和左移一格（o = −120）时，画面都是首个完整圆环在 570、右侧露出半个，区别只在盟约名称不同。因此仅凭几何无法判断是否在真正的端点，只能判断两类对齐：

- **左对齐**：首个完整圆环中心在 570，右侧可能露出半个。
- **右对齐**：末个完整圆环中心在 1350，左侧露出半个。

这对划动够用：

- **能否再划**：部分圆环露在哪一侧，就说明内容向那一侧还有延伸，这一点不受周期性影响。左对齐时右侧露出半个，说明还能左划；右对齐时左侧露出半个，说明还能右划。
- **到端点**：转移只以端点为目标，内容在端点处被夹住后回弹，所以一次足够长的划动结束后，左对齐就是真正的左端，右对齐就是真正的右端。

剩下的缺口是：离端点整数格的位置会被当作端点。例如 9 个盟约时，偏移 −60 和 −180 都是左侧半环在 510、末个完整圆环在 1350，前者看不到第 9 个盟约。这种位置只在手动停留，或划动恰好停在格点上时出现：F 帧 41 是移动中的帧，偏移 −58、末环 1352，正好落在 ±2 的边界上。后果是少提供一个方向的转移，或者把一次没到端点的划动误判为确认。两者都不会产生危险输入，但「到达真正端点」只在划动能夹到端点的假设下成立，这个假设要由实机测试证明。因此确认只保证对齐，不保证端点；需要绝对位置时，用盟约名称识别（见「后续」）。

### 视图位置的判定

单帧判定：

1. 在圆环行找出所有圆环中心，按锚点换算到基准坐标。
2. 先判 `fits`：没有部分圆环、圆环连续且关于 x = 960 对称。A 帧的两个圆环在 900 和 1020，若先按格点外推，780 和 1140 处会被当作缺失，所以这一步必须在格点检查之前。
3. 其余情况拟合间距 120 的格点，求出偏移，残差不超过 2 基准像素。可见区内（含渐隐带）每个格点要么有完整圆环，要么在渐隐带内有部分圆环，否则判为空。这一条同时排除越界：越界时可见区内会出现没有圆环的格点，例如 B 帧 12–15 右侧的空白。
4. 按对齐方式取值：

| 值 | 条件 | 提供的转移 |
| --- | --- | --- |
| `left_aligned` | 首个完整圆环中心 570 ± 2，左侧没有部分圆环，右侧有 | `to_end` |
| `right_aligned` | 末个完整圆环中心 1350 ± 2，右侧没有部分圆环，左侧有 | `to_start` |
| `between` | 两侧都有部分圆环 | `to_end` 和 `to_start` |
| `fits` | 没有部分圆环，全部圆环关于 x = 960 对称（A 帧 25–27、42–47） | 无 |
| 空 | 其他情况：某侧没有部分圆环且该侧端圆环不在对齐位置（越界，或下一个圆环恰好藏在可见区外，两者无法区分）、没有圆环、锚点缺失、拟合失败、遮挡、证据冲突、不支持的布局 | 无 |

判定只用几何，不需要盟约名称和总数 n，开战重排也不影响。部分圆环的检测以半强度边 515 和 1404 为界，具体阈值由离线标注校准。

### 合成规则

视图位置与画面类别一样只取最新证据，不跨画面沿用：

- 候选值要在同一源状态 ID、同一画面类别和阶段的连续 2 帧中相同，且两帧偏移相差不超过 1 基准像素，才会发布。第一帧发布空。非普通局内画面或缺证据的帧清空候选。合成层没有状态 ID，实现以两帧读出的阶段和回合都相同代替；阶段或回合未读出的帧不发布，也清空候选。
- 越界和动画中途的帧可能恰好经过某个对齐位置：F 帧 28 离右对齐只差 0.6 像素，下一帧仍在左移。所以这条去抖规则是必需的。
- 发布的值变化（包括变为空或由空变为有值），或可执行转移变化时，状态版本加一。只有偏移抖动、发布值和转移都不变时不加。

时序：去抖的两帧都必须采于 release 提交之后，并用同一相位计算偏移。例如 1 秒采样时第 1 帧仍在回弹，第 2、3 帧稳定，则约第 3 秒可以确认，早于 5 s 的确认超时。帧必须在超时前送入观测入口。采样再慢只会增加超时暂停的风险。

### 转移定义

转移由纯函数根据已确认状态 ID、客户区尺寸、已发布的视图位置和两侧是否有部分圆环给出，坐标常量以 1920×1080 基准写在一处：

| 转移 ID | 路径（基准） | 效果 |
| --- | --- | --- |
| `hud.covenants.to_end` | (1370, 132) → (550, 132) | `ShiftView{当前, right_aligned}` |
| `hud.covenants.to_start` | (550, 132) → (1370, 132) | `ShiftView{当前, left_aligned}` |

- 候选安全区为 [530, 1390) × [94, 170)：可见区左右各收约 20，纵向限于圆环行。审查核对了 A–D 全部帧：区内没有付费控件、「协议数据库」入口或其他 HUD 控件。例外是休整 B 帧 8、9 和 C 帧 18：场上干员的「Ⅱ」标记（约 [944, 986) × [107, 150)）落在区内并与路径相交，干员本体的点击范围从 y ≈ 217 开始，在安全区之外；用户实测点击标记本身也不会选中干员（见「发布前提」第 1 项）。
- 按点击工具的结果确认规则：观测到 `to` 即确认；观测到等于 `from` 的值、空或加载帧时继续等待，持续未结算则超时暂停；其他已知值（另一对齐位置、`fits`，或从对齐位置出发时的 `between`）立即暂停（`unexpected_state`）。作战结果层这类空状态 ID 的帧只拒绝该帧，后续有效帧仍可结算。
- 移动时长 200 ms，沿用上文时序表的缺省值。
- 一次划动够不着端点时，结果为 `between`、空、`from` 或误认为端点，见「周期性」。按 1:1 拖动比例，n = 15 时溢出 900 才超过 820；实际比例未测，不据此推断上限。不做分段划动。

以下是设计时的假设。实机 30 次完整划动全部到达端点并得到确认，没有打开浮层；拖动比例、惯性距离和回弹时长没有单独测量：

- 820 基准像素、200 ms 的路径在溢出不超过有效拖动距离时一定到达端点，且不受惯性影响。依据是内容在端点处被夹住、回弹到端点；拖动比例和惯性距离未测。推测：若 HUD 使用 Unity UGUI 的 ScrollRect，静止一帧只让速度衰减约 17%，20 ms 终点停留不足以消除惯性。
- 200 ms 的直线拖动会被游戏判为拖动而不是点击。
- 回弹只持续约 1 帧。

### 发布前提

以下全部满足之前，不发布任何 HUD 划动转移。三项均已满足，第 2 项的范围限制继续有效：

1. **干员标记**。2026-12-13 用户手动标定（休整第 7 回合，2560×1440 截图，地图最上一行站着干员）：盟约的点击范围向下延伸到名称下方，干员的点击范围从约 y = 217 基准像素开始（截图中光标尖端约在原图 (1350, 290)），两者在同一点相接。干员精灵的头部画在盟约名称后面，但不响应点击。安全区下沿 170 距该边界约 47 像素，所以在安全区内按下不会选中最上一行的干员。飘在盟约栏上的「Ⅱ」等级标记（B 帧 8、9，C 帧 18；截图中约 [945, 975) × [109, 146)）用户点击后没有选中干员。此项已满足。
2. **适用范围**。只在宽高比介于 4:3 与 16:9 之间（`W/s = 1920`，下限沿用画面分析支持的布局）、默认皮肤、UI 缩放 100（s ≥ 0.75）下提供。更宽的比例需补样本，以确定横向停靠。
3. **实机测试**。上述假设由程序划动实测验证，包括 200 ms 路径、端点到达和重复执行的稳定性。此项已满足（2026-12-24），环境、样本量和限制见[实机结果](swipe-live-test.md#实机结果)。

战斗中划动时如果战斗结束，作战结果层按 `arkocr-input.md` 返回 unknown，状态 ID 为空，帧被拒绝并继续等待，直到超时暂停，不会立即暂停。

### 分层位置

| 层 | 新增内容 |
| --- | --- |
| 单帧识别 | 盟约栏观测：圆环中心、拟合的偏移、两侧部分圆环、单帧判定，未判定时附原因。写入分析结果和状态记录。实现：`covenant_bar.hpp`（共享类型）、`covenant_bar_detection.hpp` 与 `covenant_bar.cpp`（检测和判定），记录格式见 [状态记录](state-records.md) |
| 状态合成 | `view_position` 字段和上述去抖规则，见 [跨帧状态合成](state-synthesis.md)；`replay-states` 输出该字段 |
| 转移定义 | `hud_covenant_swipes(...)` 纯函数（`hud_swipes.hpp`），返回 `SwipeTransition` |
| 组装 `ConfirmedClickState` | `confirmed_state()`（`confirmed_state.hpp`），见[状态组装](swipe-live-test.md#状态组装) |

### 后续：盟约名称

盟约层数的读取本来就要识别每个图标是哪个盟约。有了名称识别，视图位置可以加入首个完整圆环的盟约名，变成绝对位置，消除「周期性」一节的缺口；划动确认也可以同时核对名称确实变化。这一步不阻塞划动。

### 离线验证

单帧标签：

| 标签 | 帧 |
| --- | --- |
| `left_aligned` | B 1–8、C 23–26、D 11–17、35–38、E 1–5、35–36、F 20–24、50–53 |
| `right_aligned` | B 16–23、C 1–9、D 24–26、50–54、E 20–23、F 34–38；孤帧 F 28（−180.55）、F 41（−58，边界） |
| `between` | B 9、D 18（两侧都截断） |
| `fits` | A 25–27、42–47 |
| 空 | A 1–8（无图标）；越界的 B 10–15、C 11–22、D 19–23、28–34、40–41、E 9–19、28–34、F 28–33、43–48；D 6–7、F 17–19 过渡帧；D 42 起和 F 1–16 按画面类别处理 |

其余移动中的帧（C 10、D 27、39、E 6–8、24–27、F 25–27、39–40、42）单帧判定为 `between` 或空，取决于两侧是否各有部分圆环，实现时按拟合结果逐帧标注。几何标签只描述单帧画面，与「是否越界或移动中」的真值分开记录：F 28、41 的几何标签是 `right_aligned`，但真值是移动中的帧，合成后不发布；F 49（+0.86）与 F 50（0）的几何满足去抖，但完整分析中 F 47–49 的休整文字锚点读不全，画面类别为 unknown，所以实际由 F 51 发布 `left_aligned`，晚一帧，不影响正确性。

干员等级标记（「Ⅱ」框）在 B 1、9，C 18，E 1、8 出现在安全区内，其中 E 8 和 B 9 穿过路径所在的 y = 132；F 25、32 的标记从 y ≈ 157 起侵入安全区，但不穿过路径。这些帧作为识别的遮挡样例，用来确认标记不影响圆环拟合。A 帧 10 是选中干员的立绘进入盟约栏，属于另一种画面，应排除在判定之外。

合成标签由单帧标签推出：每段稳定位置的第一帧为空，单帧的 `between` 和孤立的对齐帧都不发布。

- 这六包都是 `arkocr-package/3`（读取器自 #12 起支持）。标签测试用 `load_arkocr_frame` 读取解压后的帧，经 `STRONGHOLD_DEVELOPMENT_COVENANT_PACKAGES` 指向私有目录，未设置时跳过；D 帧 6–7、F 帧 17–19 的几何为左对齐，需同时设 `STRONGHOLD_MAA_ROOT`，经完整分析确认画面类别把它们排除。样本不入库。
- 实现结果（2026-12-13）：六包标签帧 176/176 通过（A 17、B 23、C 26、D 38、E 36、F 36）。检测在 y = 132 处对候选中心取 48 个角度，比较半径 35–37 的环线与半径 31、42 的亮度；渐隐带外的角度不计，通过率至少 0.6 且至少 16 个有效角度才算圆环，中心在 553 以左或 1366 以右的记为部分圆环。完整圆环中心与名义值相差约 0.1 像素，「Ⅱ」标记只让所在圆环偏约 0.6 像素。F 帧 17–53 经分析、状态记录和 `replay-states` 重放：F 28、41 不发布，F 35 起发布 `right_aligned`，F 51 起发布 `left_aligned`。
- 924 份 WGC 存档的回归门禁只有 `covenant_bar` 和 `recognizer_version` 两个键变化。这些存档使用皮肤 mod，圆环为暗蓝色，普通画面全部为 `no_rings`；检测只按默认皮肤校准。
- 转移定义用纯函数单元测试：提供条件、安全区包含两端点、宽于 16:9 时不提供、16:9 与 16:10 换算后的客户区坐标。

## 实机测试与权限封装

沿用[点击工具](click-tool.md#实机测试与权限封装)的约束：不得点击或划动进入「协议数据库」，按下点、路径和安全区都不得覆盖该入口。探针在测试会话开始时申请一次管理员权限，同一会话内复用已提权进程逐次执行尝试，会话结束即退出。划动与点击是同一探针进程的两种请求，不另建提权流程，也不为两类操作各建 workflow 实例。

探针的进程结构、触发方式、状态组装和验收步骤见[划动接线与实机验收设计](swipe-live-test.md)。探针不提供裸坐标注入、任意命令、外部伪造识别结果或绕过校验的测试模式。

## 验证计划

### 离线测试

沿用 `click_tests.cpp` 的假时钟、阻塞输入和授权替身，增加记录每次调用及时间的假 `SwipeInput`，其 `wait_until` 推进假时钟并可由急停唤醒。

| 组别 | 必须观察到的结果 |
| --- | --- |
| 计划 | `plan_swipe` 缺省路径在 10 ms 步距下为 20 步，首步 60 ms，终点 250 ms；13 ms 步距下为 16 步；非整步时长、反向、斜线的末点恰为 `end`；同一输入得到同一计划；步数不超过 250。 |
| 准入 | 旧版本、错来源、重复或已结算 ID、两表重复转移 ID、`click()` 与 `swipe()` 互选转移、零位移、时长越界、适配器步距越界、安全区越出客户区、端点在安全区外、安全区与 paid 区域相交、视图位置不等于 `from` 或未知：各自返回对应拒绝码，且不调用任何输入。 |
| 释放保证 | `press` 为 `not_applied` 时无释放；为 `unknown` 时恰好一次释放并锁存故障；第 k 次移动失败时恰好一次释放，`last_applied_point` 为第 k−1 点；`release` 失败后点击和划动都被拒绝，`resume()` 不能清除。 |
| 急停 | 分别在按下后停留、移动中、终点停留时置位急停：之后无移动，恰好一次释放，阶段为 `paused/input_interrupted`，急停清除前 `resume()` 被拒绝，授权回调零调用。 |
| 节拍 | 早醒重等；预算内迟到只发最新点并记跳步数；超预算中断。 |
| 互斥 | 分别阻塞 `inspect_target`、`press`、`move`、`release` 和待确认阶段，交叉提交点击与划动，后者均立即被拒绝；`status()` 不阻塞。 |
| 确认 | `ShiftView` 下：`from`、空位置和加载帧保持等待；`to` 确认；其他已知位置暂停；非加载空状态被拒绝且不推进时间；同状态仅金币变化不确认；网络边和意外状态；跨入口在 5 秒边界只结算一次。`EnterState` 与现有点击确认测试对称。 |
| 回归 | 现有 `click_tests.cpp` 全部通过，不修改既有断言。 |

### 实机测试

需要，由用户决定是否进行，并在独立测试对话中执行。离线测试只能证明 workflow 的顺序与保证，不能证明以下决定划动能否使用的事项：

1. 先由用户手动划动 HUD，在休整和战斗中各录前帧和划动后数帧，保留原图、来源和时间。这一步不需要程序输入，满足截图需求清单中的同名一项，并确定 `ViewPositionId` 的组成、划动方向和距离。2026-12-12 已完成，结论见「HUD 盟约栏的视图位置与划动转移」。
2. 确认无害区域后，先测 `SendInput`，再测合成触控：移动序列是否被游戏识别为拖动而非点击，记录 OS 插入或提交时刻与实际节拍。合成触控另需确认游戏对 `WM_POINTER` 触控拖动的处理与鼠标拖动一致（包括 HUD 盟约栏），以及在提权探针下注入是否可用。
3. 观察线性 200 ms 加 20 ms 终点停留后有无惯性，以及重复执行的位移是否稳定。若有惯性，先尝试 MAA 策略列表的减速曲线 `3.7/0.1` 加 150 ms 释放前停留，再考虑补偿段。
4. 移动途中触发急停后，按钮确实已释放，游戏没有残留拖动状态。急停清理应先在离线替身中验证。
5. 一次提权下多次尝试仍逐次通过准入。

HUD 的结果不能推出部署或朝向可用。

## MAA 依据

源码版本为 MaaAssistantArknights `v6.22.0` 和 MaaFramework `v5.13.0`，后者是 MAA v6.22.0 控制单元下载脚本的默认版本，见 [MAA PC 截图研究](research-maa-pc-capture.md)。`v6.22.0` 标签中没有卫戍协议专用插件，卫戍协议的用法引自 `v6.23.0`，与[卫戍协议研究](research-maa-stronghold-protocol-v6.23.0.md)一致。以下是静态阅读结论，参数不能直接作为本项目的验收标准。

**MaaFramework v5.13.0（Win32 控制单元）**

- [F1] [InputUtils.h:57-136，contact 到 `WM_*BUTTON*`/`WM_MOUSEMOVE` 与 `MOUSEEVENTF_*` 的映射](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/InputUtils.h#L57-L136)。
- [F2] [MessageInput.cpp:876-955，消息方式 `touch_down`：伪激活，WithCursorPos 时屏蔽输入并保存光标，先 `WM_MOUSEMOVE`，等 10 ms 再 `WM_LBUTTONDOWN`](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/MessageInput.cpp#L876-L955)；[:976-1067，移动与抬起](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/MessageInput.cpp#L976-L1067)。
- [F3] [MessageInput.cpp:88-149，Post/SendMessage 分支与活动弹窗选择](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/MessageInput.cpp#L88-L149)。
- [F4] [Win32ControlUnitMgr.cpp:139-178，输入方法到实现的映射](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Manager/Win32ControlUnitMgr.cpp#L139-L178)。
- [F5] [SeizeInput.cpp:59-153，`SetCursorPos` 后 `SendInput` 按下、按主屏尺寸归一化的绝对移动、抬起；三处均未检查插入数](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/SeizeInput.cpp#L59-L153)。
- [F6] [ControllerAgent.cpp:488-553，`handle_swipe`：触点分支按 10 ms 线性插值，缺省 200 ms，强制末点，段末 `end_hold`](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaFramework/Controller/ControllerAgent.cpp#L488-L553)。
- [F7] [AnchoredTouchInput.h](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/AnchoredTouchInput.h)：合成触控、锚点占用主指针、遮挡时借用目标窗口的设计说明；[AnchoredTouchInput.cpp:28-45，12 ms 注入帧、约 400 ms 回收触点的注释、单帧等待和 2 秒超时](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/AnchoredTouchInput.cpp#L28-L45)；[:126-228，`touch_down/move/up`](https://github.com/MaaXYZ/MaaFramework/blob/v5.13.0/source/MaaWin32ControlUnit/Input/AnchoredTouchInput.cpp#L126-L228)。该方法由 [MaaFramework PR #1456](https://github.com/MaaXYZ/MaaFramework/pull/1456) 引入，MAA 经 [PR #18341](https://github.com/MaaAssistantArknights/MaaAssistantArknights/pull/18341) 接入 PC 端；PR 称已在明日方舟 PC 端实测点击与划动，遮挡时约 70 ms 闪烁。

**MaaAssistantArknights v6.22.0**

- [M6] [ControllerAPI.h:30-37，`SwipeIntervalMs = 2`、`TouchHoldMs = 50`，AnchoredTouch 用 13 ms](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/src/MaaCore/Controller/ControllerAPI.h#L30-L37)。
- [M7] [Win32Controller.cpp:371-501，`swipe`：MaaCore 自行对 contact 0 发 down/move/up，绕过 Framework 的高层手势；按下后 50 ms，合成触控步距 13 ms，主段失败先抬起，extra 段前停 150 ms，抬起后 50 ms；注释说明不等待会使整段滑动在毫秒级完成、被游戏判为点击，见提交 [a69afe04d6](https://github.com/MaaAssistantArknights/MaaAssistantArknights/commit/a69afe04d6)](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/src/MaaCore/Controller/Win32Controller.cpp#L371-L501)；[:675-703，准备失败也尝试抬起](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/src/MaaCore/Controller/Win32Controller.cpp#L675-L703)。
- [M8] [SwipeHelper.hpp:18-53，高分辨率可等待计时器](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/src/MaaCore/Controller/SwipeHelper.hpp#L18-L53)。
- [M9] [SwipeHelper.hpp:72-120，三次缓动 `p(t)=a·t+b·t²+c·t³`，先发送本步再等待绝对节拍，循环后补界内终点](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/src/MaaCore/Controller/SwipeHelper.hpp#L72-L120)。
- [M10] [resource/config.json:24-27，缺省时长 200 ms、extra 前停留 150 ms、extra 距离 100、extra 时长 200 ms](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/resource/config.json#L24-L27)。
- [M13] [ProcessTask.cpp:330-343，`specialParams`：时长、extra 方向、斜率乘以 10](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/src/MaaCore/Task/ProcessTask.cpp#L330-L343)；[tasks.json:4790-4803，`BattleSwipeOper`](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.22.0/resource/tasks/tasks.json#L4790-L4803)。

**MaaAssistantArknights v6.23.0（卫戍协议，后续用途参考）**

| 用途 | 参数 | 来源 |
| --- | --- | --- |
| 策略列表滚动 | (667,600)→(667,380)，200 ms，缓动 3.7/0.1，向左 extra 段，`postDelay` 300 ms；按方向交换端点；以滑块推进和前页底带匹配校验翻页，滑块到底即停 | [M14] [StrongholdProtocol.json:445-453](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/resource/tasks/StrongholdProtocol/StrongholdProtocol.json#L445-L453)；[M15] [StrongholdProtocolTaskPlugin.cpp:593-625](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp#L593-L625)、[:751-803](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp#L751-L803) |
| 从备战席拖干员、拖到出售区 | `max(300, 距离×400/1000)` ms（720p 基准像素），缓动 2.0/0.0；以朝向界面「取消」提示确认，最多 10×200 ms | [M16] [:2244-2257](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp#L2244-L2257)、[:2787-2797](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp#L2787-L2797)；[M17] [:2619-2637](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp#L2619-L2637) |
| 设置朝向 | 右划 `min(400×H/720, width−1−tile.x)` px，150 ms，线性，随后查取消提示消失 | [M18] [:3252-3268](https://github.com/MaaAssistantArknights/MaaAssistantArknights/blob/v6.23.0/src/MaaCore/Task/Stronghold/StrongholdProtocolTaskPlugin.cpp#L3252-L3268) |

本地发行包 `MAA-v6.22` 的 `resource/tasks/StrongholdProtocol/StrongholdProtocol.json` 中，`StrategyListScroll` 与 v6.23.0 标签一致；`tasks/tasks.json` 中 `BattleSwipeOper` 为 `preDelay` 400、`postDelay` 150、`specialParams` [400,100,20,0,300]。`resource/version.json` 显示资源已热更新（2026-12-09），不等同于任何标签，只作旁证。

**Windows 文档**

- [W1] [SendInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput)：返回成功插入的事件数；被 UIPI 阻止时返回值不指明原因。
- [W2] [MOUSEINPUT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-mouseinput)：`MOUSEEVENTF_VIRTUALDESK` 使绝对坐标映射到整个虚拟桌面。未给出归一化坐标反向换算为像素的公式或取整规则。
- [W3] [GetSystemMetrics](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics)：该 API 不感知 DPI，调用线程为 per-monitor DPI aware 时不应使用。
- [W4] [GetAsyncKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getasynckeystate)：`VK_LBUTTON` 反映物理左键，不随左右键交换变化；交换状态用 `GetSystemMetrics(SM_SWAPBUTTON)` 查询。
- [W5] [CreateWaitableTimerExW](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-createwaitabletimerexw)：`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` 需要 Windows 10 1803 及以上。

## 未验证

- 游戏客户端是否接受后台窗口消息；本项目点击适配器最终采用的输入方法。前台 `SendInput` 拖动已由实机确认可用。
- 合成触控：游戏对 `WM_POINTER` 触控拖动的处理是否与鼠标一致；提权探针下能否注入；进程崩溃后系统是否如 MAA 注释所说约 400 ms 回收触点；锚点窗口是否影响本项目的可见性检查。
- 合成触控的 13 ms 步距是否足够；HUD 有无惯性。`SendInput` 的 10 ms 步距、20 ms 终点停留和线性插值已足以完成 HUD 划动。
- 其他机器或窗口较多时每步适配器复验的开销。`move` 每步调用完整的 `inspect_window`，其中遍历窗口 z 序；若耗时接近步距，会触发 `late_step` 中断或使末点送达偏晚。实机单次移动最长 1.2 ms，没有跳步。
- 归一化坐标在混合 DPI、负原点多显示器下的实际落点，以及光标到位的异步延迟。
- HUD 盟约栏：7 个图标时是否溢出、`fits` 是否居中、宽于 16:9 时的横向停靠、普通战斗中 9 个盟约时的顺序、内容随拖动的比例、惯性和拖动阈值。
- 按下前的证据时效：与点击相同，只核对状态版本并复验窗口，不在按下前再取一帧。若实测发现画面能在两帧之间从安全状态切换到危险状态，再增加按下前的画面守卫。
- 本地 MAA DLL 与上述标签逐行一致；没有运行 MAA，也没有发送任何输入。
- 进程崩溃或被强制结束时无法保证释放。
