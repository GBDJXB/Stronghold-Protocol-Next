#include "stronghold/native_input.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace stronghold {
namespace {
using test_support::expect;
using test_support::expect_error;
using test_support::fixture_window;

using Time = ClickMonotonicTime;
constexpr Time ms(Time value) { return value * 10'000; }

constexpr VirtualDesktop kDesktop{-256, -128, 512, 256};
constexpr ScreenPoint kClientOrigin{-5, 20};
constexpr ScreenPoint kCursorOffStart{0, 40};
constexpr Time kAfterFirstSwipeMove = ms(1061);

ScreenPoint pixel_for(NormalizedPoint point, const VirtualDesktop& desktop) {
    const auto x = std::int64_t{point.x} * desktop.width / 65536;
    const auto y = std::int64_t{point.y} * desktop.height / 65536;
    return {desktop.left + static_cast<std::int32_t>(x), desktop.top + static_cast<std::int32_t>(y)};
}

enum class Call {
    inspect, foreground, button_state, swap_state, desktop, cursor, sleep, move_to, left_down, left_up,
};

struct MouseEvent {
    Call action;
    NormalizedPoint point;
};

class FakeClock final : public ClickClock {
public:
    std::atomic<Time> time{ms(1000)};
    std::atomic_bool fail{false};
    mutable std::atomic<unsigned> reads{0};

    Time now_100ns() const override {
        if (++reads > 4096 || fail) throw std::runtime_error("Fake clock read failed.");
        return time.load();
    }
};

class FakeMouseOs final : public MouseOs {
public:
    explicit FakeMouseOs(FakeClock& clock) : clock_(clock) {
        window.left = kClientOrigin.x;
        window.top = kClientOrigin.y;
    }

    Window window = fixture_window();
    std::uint64_t foreground = window.hwnd;
    std::uint64_t inspected_hwnd = 0;
    bool button_down = false;
    bool swapped = false;
    std::optional<VirtualDesktop> desktop = kDesktop;
    std::optional<ScreenPoint> cursor = kCursorOffStart;
    bool follow_moves = true;
    bool sleep_succeeds = true;
    std::optional<Call> throw_on;
    std::optional<Call> return_zero_on;
    bool throw_after_down = false;
    std::function<void()> on_sleep;
    std::function<void()> on_swap_state;
    std::vector<Call> calls;
    std::vector<MouseEvent> events;
    std::vector<Time> sleeps;
    std::vector<Call> inserted_buttons;

    Window inspect_window(std::uint64_t hwnd) override {
        inspected_hwnd = hwnd;
        record(Call::inspect);
        return window;
    }
    std::uint64_t foreground_window() override {
        record(Call::foreground);
        return foreground;
    }
    bool left_button_down() override {
        record(Call::button_state);
        return button_down;
    }
    bool buttons_swapped() override {
        record(Call::swap_state);
        if (on_swap_state) on_swap_state();
        return swapped;
    }
    std::optional<VirtualDesktop> virtual_desktop() override {
        record(Call::desktop);
        return desktop;
    }
    std::optional<ScreenPoint> cursor_position() override {
        record(Call::cursor);
        return cursor;
    }
    unsigned move_to(NormalizedPoint point) override {
        events.push_back({Call::move_to, point});
        record(Call::move_to);
        if (return_zero_on == Call::move_to) return 0;
        if (follow_moves && desktop) cursor = pixel_for(point, *desktop);
        return 1;
    }
    unsigned left_down() override {
        const auto inserted = insert_button(Call::left_down);
        if (inserted && throw_after_down)
            throw std::runtime_error("Fake mouse press failed after insertion.");
        return inserted;
    }
    unsigned left_up() override {
        return insert_button(Call::left_up);
    }
    bool sleep_for(Time duration) override {
        sleeps.push_back(duration);
        record(Call::sleep);
        if (!sleep_succeeds) return false;
        clock_.time += duration;
        if (on_sleep) on_sleep();
        return true;
    }

    void clear_trace() {
        calls.clear();
        events.clear();
        sleeps.clear();
        inserted_buttons.clear();
    }

private:
    unsigned insert_button(Call action) {
        events.push_back({action, {}});
        record(action);
        if (return_zero_on == action) return 0;
        inserted_buttons.push_back(action);
        button_down = action == Call::left_down;
        return 1;
    }

    void record(Call call) {
        calls.push_back(call);
        if (throw_on == call || calls.size() > 4096)
            throw std::runtime_error("Fake mouse OS call failed.");
    }

    FakeClock& clock_;
};

class DenyResume final : public ClickResumeAuthority {
public:
    bool authorize_operator_resume(const ClickRequestId&, const ClickAuthorizationId&, std::string&) override {
        return false;
    }
};

constexpr ClientPoint kStart{4, 20};
constexpr ClientPoint kEnd{124, 20};
constexpr ScreenPoint kScreenStart{kClientOrigin.x + kStart.x, kClientOrigin.y + kStart.y};
constexpr NormalizedPoint kNormalizedStart{32640, 43008};
constexpr NormalizedPoint kNormalizedEnd{48000, 43008};
constexpr ClientPoint kMoveTarget{54, 30};
constexpr NormalizedPoint kNormalizedMoveTarget{39040, 45568};

struct NativeFixture {
    FakeClock clock;
    FakeMouseOs os{clock};
    std::atomic_bool stop{false};
    SendInputAdapter adapter{os, clock, stop};
    Window window = os.window;
    SwipeTransition swipe_transition{
        "swipe", "source", {1, 10, 131, 31}, {kStart, kEnd}, ShiftView{"from", "to"},
    };
    SwipeSubmission swipe{window, "drag", swipe_transition, ms(10)};
    ClickSubmission click{window, kStart, "tap"};

    void press_and_clear() {
        expect(adapter.press(swipe).outcome == InputOutcome::applied, "Fake press setup failed.");
        os.clear_trace();
    }
};

void expect_report(InputReport report, InputOutcome outcome, const char* code) {
    expect(report.outcome == outcome && report.code == code, code);
}

void test_normalization() {
    const VirtualDesktop desktop{-7, -11, 4, 8};
    expect(normalize_to_virtual_desktop({-7, -11}, desktop) == NormalizedPoint{0, 0} &&
               normalize_to_virtual_desktop({-4, -11}, desktop) == NormalizedPoint{49152, 0} &&
               normalize_to_virtual_desktop({-7, -4}, desktop) == NormalizedPoint{0, 57344} &&
               normalize_to_virtual_desktop({-4, -4}, desktop) == NormalizedPoint{49152, 57344},
           "Negative desktop origin or corner normalization was incorrect.");
    expect(normalize_to_virtual_desktop({-6, -9}, {-7, -11, 3, 5}) == NormalizedPoint{21846, 26215},
           "Normalization must round fractional coordinates up.");
    for (const auto outside : {ScreenPoint{-8, -11}, ScreenPoint{-3, -11},
                               ScreenPoint{-7, -12}, ScreenPoint{-7, -3},
                               ScreenPoint{std::numeric_limits<std::int32_t>::max(), -11}}) {
        expect(!normalize_to_virtual_desktop(outside, desktop), "Outside desktop point was accepted.");
    }
    for (const auto extent : {-1, 0, 32768}) {
        expect(!normalize_to_virtual_desktop({0, 0}, {0, 0, extent, 1}) &&
                   !normalize_to_virtual_desktop({0, 0}, {0, 0, 1, extent}),
               "Out-of-range desktop extent was accepted.");
    }

    const auto round_trips = [](std::int32_t value, std::int32_t extent, std::int32_t offset) {
        const auto scaled = std::int64_t{value} * extent;
        return value >= 0 && value <= 65535 &&
               scaled / 65536 == offset && (scaled + 32768) / 65536 == offset;
    };
    for (std::int32_t width = 1; width <= 32767; ++width) {
        const auto height = 32768 - width;
        const VirtualDesktop trial{-19000, -15000, width, height};
        for (const auto divisor : {1, 2, 3, 7, 29}) {
            const auto x = (width - 1) / divisor;
            const auto y = height - 1 - (height - 1) / divisor;
            const auto normalized = normalize_to_virtual_desktop({trial.left + x, trial.top + y}, trial);
            if (!normalized || !round_trips(normalized->x, width, x) || !round_trips(normalized->y, height, y)) {
                throw Error("test_failed", "Normalized point failed floor or nearest-pixel round trip at " +
                    std::to_string(width) + "x" + std::to_string(height) + " offset (" +
                    std::to_string(x) + ", " + std::to_string(y) + ").");
            }
        }
    }
}

struct InputFailure {
    const char* code;
    void (*arrange)(NativeFixture&);
    std::vector<Call> attempts;
    InputOutcome outcome = InputOutcome::not_applied;
    bool press_only = false;
};

void expect_failed_input_trace(const NativeFixture& fixture, const InputFailure& failure) {
    expect(std::ranges::equal(fixture.os.events, failure.attempts, {}, &MouseEvent::action) &&
               fixture.os.inserted_buttons.empty(),
           "Failed input inserted a button event or attempted unexpected input.");
}

void test_press_and_click_down() {
    {
        NativeFixture fixture;
        fixture.os.follow_moves = false;
        fixture.os.on_sleep = [&] { fixture.os.cursor = kScreenStart; };
        expect_report(fixture.adapter.hover(fixture.window, kStart), InputOutcome::applied, "");
        expect(fixture.os.events.size() == 1 && fixture.os.events.front().action == Call::move_to &&
                   fixture.os.events.front().point == kNormalizedStart &&
                   fixture.os.sleeps == std::vector<Time>{ms(1)} &&
                   fixture.os.cursor == kScreenStart && fixture.os.inserted_buttons.empty(),
               "Hover must move once and wait for arrival without a button event.");
        expect_report(fixture.adapter.move(fixture.swipe, kMoveTarget),
                      InputOutcome::not_applied, "pointer_conflict");
        expect(fixture.os.events.size() == 1, "Hover must not enable swipe moves.");
    }
    {
        NativeFixture fixture;
        expect(fixture.adapter.step_100ns() == ms(10), "SendInput cadence must be 10 ms.");
        expect(fixture.adapter.press(fixture.swipe).outcome == InputOutcome::applied,
               "A valid swipe press was refused.");
        expect(fixture.os.calls == std::vector{Call::inspect, Call::foreground, Call::button_state,
                   Call::swap_state, Call::desktop, Call::move_to, Call::cursor, Call::inspect,
                   Call::foreground, Call::button_state, Call::swap_state, Call::left_down},
               "Swipe press did not inspect, move, settle, recheck, and press in the required order.");
        expect(fixture.os.inspected_hwnd == fixture.window.hwnd &&
                   fixture.os.events.front().point == kNormalizedStart,
               "Swipe press used the wrong window or normalized start.");
    }
    {
        NativeFixture fixture;
        fixture.os.follow_moves = false;
        fixture.os.on_sleep = [&] {
            if (fixture.os.sleeps.size() == 3) fixture.os.cursor = kScreenStart;
        };
        expect(fixture.adapter.press(fixture.swipe).outcome == InputOutcome::applied,
               "Press refused a cursor that settled after three slices.");
        expect(fixture.os.sleeps == std::vector<Time>(3, ms(1)),
               "Press did not wait in 1 ms slices for exact cursor arrival before pressing.");
    }
    {
        NativeFixture fixture;
        fixture.os.follow_moves = false;
        fixture.os.on_sleep = [&] {
            fixture.clock.time += kCursorSettleTimeout100ns;
            fixture.os.cursor = kScreenStart;
        };
        expect_report(fixture.adapter.press(fixture.swipe), InputOutcome::applied, "");
    }

    using enum Call;
    const InputFailure cases[]{
        {"window_changed", [](NativeFixture& f) { ++f.os.window.left; }},
        {"window_changed", [](NativeFixture& f) { f.os.window.title = "Unrelated window"; }},
        {"window_changed", [](NativeFixture& f) { f.os.window.minimized = true; }},
        {"window_changed", [](NativeFixture& f) { f.os.throw_on = Call::inspect; }},
        {"focus_lost", [](NativeFixture& f) { f.os.foreground = 0; }},
        {"button_already_down", [](NativeFixture& f) { f.os.button_down = true; }},
        {"buttons_swapped", [](NativeFixture& f) { f.os.swapped = true; }},
        {"desktop_unavailable", [](NativeFixture& f) { f.os.desktop.reset(); }},
        {"point_outside_desktop", [](NativeFixture& f) { f.os.desktop->left = 0; }},
        {"emergency_stop", [](NativeFixture& f) { f.stop = true; }},
        {"emergency_stop", [](NativeFixture& f) {
             f.os.follow_moves = false;
             f.os.on_sleep = [&f] { f.stop = true; };
         }, {move_to}},
        {"emergency_stop", [](NativeFixture& f) {
             f.os.on_swap_state = [&f] {
                 if (f.os.cursor == kScreenStart) f.stop = true;
             };
         }, {move_to}, InputOutcome::not_applied, true},
        {"input_not_inserted", [](NativeFixture& f) { f.os.return_zero_on = move_to; }, {move_to}},
        {"cursor_unavailable", [](NativeFixture& f) { f.os.follow_moves = false; f.os.cursor.reset(); }, {move_to}},
        {"cursor_not_settled", [](NativeFixture& f) { f.os.follow_moves = false; }, {move_to}},
        {"os_failure", [](NativeFixture& f) { f.os.throw_on = Call::foreground; }},
        {"os_failure", [](NativeFixture& f) { f.os.throw_on = Call::move_to; }, {move_to}},
        {"os_failure", [](NativeFixture& f) { f.os.throw_on = Call::cursor; }, {move_to}},
        {"os_failure", [](NativeFixture& f) { f.os.follow_moves = false; f.os.sleep_succeeds = false; }, {move_to}},
        {"input_not_inserted", [](NativeFixture& f) { f.os.return_zero_on = left_down; }, {move_to, left_down}, InputOutcome::not_applied, true},
    };
    const auto check_refusal_trace = [](const NativeFixture& f, const InputFailure& failure) {
        expect_failed_input_trace(f, failure);
        if (std::string_view{failure.code} == "cursor_not_settled") {
            expect(f.clock.time == ms(1050) && f.os.sleeps == std::vector<Time>(50, ms(1)),
                   "Unsettled cursor must time out at 50 ms with 1 ms sleeps.");
        }
    };
    for (const auto& failure : cases) {
        NativeFixture swipe;
        failure.arrange(swipe);
        expect_report(swipe.adapter.press(swipe.swipe), failure.outcome, failure.code);
        check_refusal_trace(swipe, failure);

        NativeFixture click;
        failure.arrange(click);
        expect_report(click.adapter.press(click.click), failure.outcome, failure.code);
        check_refusal_trace(click, failure);

        if (!failure.press_only) {
            NativeFixture hover;
            failure.arrange(hover);
            expect_report(hover.adapter.hover(hover.window, kStart), failure.outcome, failure.code);
            check_refusal_trace(hover, failure);
        }
    }

    NativeFixture swipe;
    swipe.os.throw_on = Call::left_down;
    expect_report(swipe.adapter.press(swipe.swipe), InputOutcome::unknown, "os_failure");
    expect(std::ranges::equal(swipe.os.events, std::vector{move_to, left_down}, {}, &MouseEvent::action) &&
               swipe.os.inserted_buttons.empty(),
           "An unknown swipe press must leave release to the workflow.");

    NativeFixture click;
    click.os.throw_after_down = true;
    expect_report(click.adapter.press(click.click), InputOutcome::unknown, "os_failure");
    expect(std::ranges::equal(click.os.events, std::vector{move_to, left_down}, {}, &MouseEvent::action) &&
               click.os.inserted_buttons == std::vector{left_down} && click.os.button_down,
           "The adapter must leave release of an unknown click press to the workflow.");
}

void test_press_rechecks() {
    using enum Call;
    const InputFailure cases[]{
        {"window_changed", [](NativeFixture& f) { ++f.os.window.left; }, {move_to}},
        {"focus_lost", [](NativeFixture& f) { f.os.foreground = 0; }, {move_to}},
        {"button_already_down", [](NativeFixture& f) { f.os.button_down = true; }, {move_to}},
        {"buttons_swapped", [](NativeFixture& f) { f.os.swapped = true; }, {move_to}},
    };
    for (const auto& failure : cases) {
        NativeFixture fixture;
        fixture.os.follow_moves = false;
        fixture.os.on_sleep = [&] {
            failure.arrange(fixture);
            fixture.os.cursor = kScreenStart;
        };
        expect_report(fixture.adapter.press(fixture.swipe), InputOutcome::not_applied, failure.code);
        expect_failed_input_trace(fixture, failure);
    }
}

void test_press_deadline() {
    constexpr auto deadline = ms(1001);
    for (const auto after_check : {deadline, deadline + 1}) {
        NativeFixture fixture;
        const SwipeSubmission swipe{fixture.window, "drag", fixture.swipe_transition, ms(10), deadline};
        fixture.os.on_swap_state = [&] {
            if (fixture.os.cursor == kScreenStart) fixture.clock.time = after_check;
        };
        if (after_check == deadline) {
            expect_report(fixture.adapter.press(swipe), InputOutcome::applied, "");
            expect(fixture.os.inserted_buttons == std::vector{Call::left_down},
                   "A swipe may press exactly at its deadline.");
        } else {
            expect_report(fixture.adapter.press(swipe), InputOutcome::not_applied, "press_expired");
            expect(fixture.os.events.size() == 1 && fixture.os.events.front().action == Call::move_to &&
                       fixture.os.inserted_buttons.empty(),
                   "A deadline crossed during the second target check must prevent the button event.");

            fixture.os.clear_trace();
            expect_report(fixture.adapter.press(fixture.click), InputOutcome::applied, "");
            expect(fixture.os.inserted_buttons == std::vector{Call::left_down}, "A click has no press deadline.");
        }
    }
}

void test_move() {
    {
        NativeFixture fixture;
        fixture.press_and_clear();
        fixture.os.cursor = ScreenPoint{kScreenStart.x + 2, kScreenStart.y - 2};
        expect(fixture.adapter.move(fixture.swipe, kMoveTarget).outcome == InputOutcome::applied,
               "Move refused a cursor within two pixels on both axes.");
        expect(fixture.os.calls == std::vector{Call::inspect, Call::foreground, Call::cursor,
                                             Call::desktop, Call::move_to} &&
                   fixture.os.events.front().point == kNormalizedMoveTarget,
               "Move did not check the source, foreground and cursor before sending the screen target.");
        expect(fixture.adapter.move(fixture.swipe, kEnd).outcome == InputOutcome::applied,
               "Applied move did not become the new cursor reference.");
    }
    for (const auto drift : {ScreenPoint{3, 0}, ScreenPoint{0, -3}}) {
        NativeFixture fixture;
        fixture.press_and_clear();
        fixture.os.cursor = ScreenPoint{kScreenStart.x + drift.x, kScreenStart.y + drift.y};
        expect_report(fixture.adapter.move(fixture.swipe, kMoveTarget), InputOutcome::not_applied,
                      "pointer_conflict");
        expect(fixture.os.events.empty(), "Move attempted input after a three-pixel cursor displacement.");
    }
    {
        NativeFixture fixture;
        fixture.os.cursor = kScreenStart;
        expect_report(fixture.adapter.move(fixture.swipe, kMoveTarget), InputOutcome::not_applied,
                      "pointer_conflict");
        expect(fixture.os.events.empty(), "Move attempted input without a successful press.");
    }

    using enum Call;
    const InputFailure cases[]{
        {"window_changed", [](NativeFixture& f) { ++f.os.window.width; }},
        {"window_changed", [](NativeFixture& f) { f.os.throw_on = Call::inspect; }},
        {"focus_lost", [](NativeFixture& f) { f.os.foreground = 0; }},
        {"cursor_unavailable", [](NativeFixture& f) { f.os.cursor.reset(); }},
        {"desktop_unavailable", [](NativeFixture& f) { f.os.desktop.reset(); }},
        {"point_outside_desktop", [](NativeFixture& f) { f.os.desktop->width = 256; }},
        {"emergency_stop", [](NativeFixture& f) { f.stop = true; }},
        {"os_failure", [](NativeFixture& f) { f.os.throw_on = Call::cursor; }},
        {"input_not_inserted", [](NativeFixture& f) { f.os.return_zero_on = move_to; }, {move_to}},
        {"os_failure", [](NativeFixture& f) { f.os.throw_on = Call::move_to; }, {move_to},
         InputOutcome::unknown},
    };
    for (const auto& failure : cases) {
        NativeFixture fixture;
        fixture.press_and_clear();
        failure.arrange(fixture);
        expect_report(fixture.adapter.move(fixture.swipe, kMoveTarget), failure.outcome, failure.code);
        expect_failed_input_trace(fixture, failure);
    }
}

void test_release_and_click_up() {
    for (const auto outcome : {InputOutcome::applied, InputOutcome::not_applied, InputOutcome::unknown}) {
        const auto arrange = [outcome](FakeMouseOs& os) {
            os.window = {};
            os.foreground = 0;
            os.cursor = ScreenPoint{100, 100};
            if (outcome == InputOutcome::not_applied) os.return_zero_on = Call::left_up;
            os.throw_on = outcome == InputOutcome::unknown ? Call::left_up : Call::inspect;
        };
        NativeFixture swipe;
        swipe.press_and_clear();
        arrange(swipe.os);
        swipe.stop = true;
        const auto report = swipe.adapter.release(swipe.swipe);
        expect(report.outcome == outcome, "Swipe release returned the wrong outcome.");
        if (outcome == InputOutcome::not_applied)
            expect(report.code == "input_not_inserted", "Release lost zero-count code.");
        if (outcome == InputOutcome::unknown)
            expect(report.code == "os_failure", "Release lost send exception code.");
        expect(swipe.os.calls == std::vector{Call::left_up}, "Swipe release must only attempt one left-up event.");
        swipe.os.window = swipe.window;
        swipe.os.foreground = swipe.window.hwnd;
        swipe.os.cursor = kScreenStart;
        swipe.os.throw_on.reset();
        swipe.os.clear_trace();
        expect_report(swipe.adapter.move(swipe.swipe, kMoveTarget), InputOutcome::not_applied, "pointer_conflict");
        expect(swipe.os.events.empty(), "Swipe release left a stale cursor reference.");

        NativeFixture click;
        expect_report(click.adapter.press(click.click), InputOutcome::applied, "");
        click.os.clear_trace();
        arrange(click.os);
        click.stop = true;
        const auto click_release = click.adapter.release(click.click);
        expect(click_release.outcome == report.outcome && click_release.code == report.code,
               "Click and swipe releases must report the same OS outcome and code.");
        expect(click.os.calls == std::vector{Call::left_up}, "Click release must only attempt one left-up event.");
    }
}

void test_wait_until() {
    {
        NativeFixture fixture;
        fixture.clock.fail = true;
        const std::atomic_bool stop{true};
        expect(fixture.adapter.wait_until(ms(1005), stop) == SwipeWait::stopped &&
                   fixture.clock.reads == 0 && fixture.os.calls.empty(),
               "An active stop must be seen before reading the clock or sleeping.");
    }
    {
        NativeFixture fixture;
        std::atomic_bool stop{false};
        fixture.os.on_sleep = [&] { stop = true; fixture.clock.fail = true; };
        expect(fixture.adapter.wait_until(ms(1005), stop) == SwipeWait::stopped &&
                   fixture.os.sleeps == std::vector{ms(1)} && fixture.clock.reads == 1,
               "Stop set during sleep must be seen at the next slice, before reading the clock.");
    }
    {
        NativeFixture fixture;
        const std::atomic_bool stop{false};
        const Time deadline = ms(1002) + 1234;
        expect(fixture.adapter.wait_until(deadline, stop) == SwipeWait::reached &&
                   fixture.clock.time == deadline &&
                   fixture.os.sleeps == std::vector<Time>{ms(1), ms(1), 1234},
               "Wait must reach the exact deadline using at most 1 ms per slice.");
        fixture.os.clear_trace();
        expect(fixture.adapter.wait_until(deadline, stop) == SwipeWait::reached && fixture.os.calls.empty(),
               "Wait slept at an already-reached deadline.");
    }
    for (const auto throws : {false, true}) {
        NativeFixture fixture;
        const std::atomic_bool stop{false};
        if (throws)
            fixture.os.throw_on = Call::sleep;
        else
            fixture.os.sleep_succeeds = false;
        expect(fixture.adapter.wait_until(ms(1005), stop) == SwipeWait::failed &&
                   fixture.os.calls == std::vector{Call::sleep},
               "A sleep failure must terminate waiting on the first attempt.");
    }
    {
        NativeFixture fixture;
        fixture.clock.fail = true;
        const std::atomic_bool stop{false};
        expect(fixture.adapter.wait_until(ms(1005), stop) == SwipeWait::failed && fixture.os.calls.empty(),
               "A clock exception must fail waiting without an OS call.");
    }
}

void test_inspect_target() {
    NativeFixture fixture;
    fixture.os.window.title = "Updated target";
    expect(fixture.adapter.inspect_target(fixture.window).title == fixture.os.window.title &&
               fixture.os.inspected_hwnd == fixture.window.hwnd &&
               fixture.os.calls == std::vector{Call::inspect},
           "Click target inspection must forward the window handle and return the OS snapshot.");
    fixture.os.throw_on = Call::inspect;
    bool propagated = false;
    try {
        (void)fixture.adapter.inspect_target(fixture.window);
    } catch (const std::runtime_error& error) {
        propagated = std::string_view{error.what()} == "Fake mouse OS call failed.";
    }
    expect(propagated, "Click target inspection must propagate the OS error.");
}

struct WorkflowFixture : NativeFixture {
    DenyResume authority;
    ClickWorkflow workflow{adapter, adapter, stop, clock, authority};
    ConfirmedClickState source{
        "source", 7, window,
        {{"click", "source", "next", {20, 40, 61, 61}, ClickAction::ordinary}},
        {}, {swipe_transition}, ViewPositionId{"from"},
    };

    WorkflowFixture() {
        expect(workflow.observe({"seed", source, clock.time.load() - 1, false}).accepted,
               "Native input workflow rejected its fixture state.");
    }
    SwipeResult run_swipe() {
        return workflow.swipe({"drag", window, source.id, source.version, swipe_transition.id});
    }
};

void test_unknown_click_press_disables_input() {
    WorkflowFixture fixture;
    fixture.os.throw_after_down = true;
    (void)fixture.workflow.click(
        {"tap", fixture.window, fixture.source.id, fixture.source.version, "click", ClientPoint{40, 50}});
    expect(!fixture.workflow.status().input_enabled,
           "An OS exception after inserting a press must disable input.");
}

void test_workflow_integration() {
    {
        WorkflowFixture fixture;
        const auto result = fixture.run_swipe();
        expect(result.admitted && result.submitted && result.code == "ok" &&
                   result.phase == ClickPhase::pending_confirmation,
               "Fake SendInput swipe did not enter workflow confirmation.");
        const auto& events = fixture.os.events;
        expect(events.size() == 23 && events[0].action == Call::move_to &&
                   events[0].point == kNormalizedStart && events[1].action == Call::left_down &&
                   events.back().action == Call::left_up,
               "Default swipe must start with move/down, perform 20 moves, and end with up.");
        expect(std::all_of(events.begin() + 2, events.end() - 1, [](const MouseEvent& event) {
                   return event.action == Call::move_to;
               }) && events[21].point == kNormalizedEnd,
               "Default swipe moves must end at the normalized endpoint.");
    }
    {
        WorkflowFixture fixture;
        fixture.os.on_sleep = [&] {
            if (fixture.clock.time == kAfterFirstSwipeMove) fixture.os.cursor->x += 20;
        };
        const auto result = fixture.run_swipe();
        expect(result.admitted && !result.submitted && result.code == "swipe_interrupted" &&
                   result.phase == ClickPhase::paused && result.event.swipe &&
                   result.event.swipe->interrupt_code == "pointer_conflict" &&
                   result.event.swipe->applied_moves == 1 &&
                   result.event.swipe->release == InputOutcome::applied,
               "User mouse jump did not interrupt the swipe and release the button.");
        const auto& events = fixture.os.events;
        expect(events.size() == 4 && events[0].action == Call::move_to &&
                   events[1].action == Call::left_down && events[2].action == Call::move_to &&
                   events[3].action == Call::left_up,
               "Interrupted swipe must stop movement and issue exactly one left-up.");
    }
    {
        WorkflowFixture fixture;
        const auto result = fixture.workflow.click(
            {"tap", fixture.window, fixture.source.id, fixture.source.version, "click", ClientPoint{40, 50}});
        const auto& events = fixture.os.events;
        expect(result.admitted && result.submitted && result.code == "ok" &&
                   result.phase == ClickPhase::pending_confirmation &&
                   events.size() == 3 && events[0].action == Call::move_to &&
                   events[0].point == NormalizedPoint{37248, 50688} &&
                   events[1].action == Call::left_down && events[2].action == Call::left_up,
               "Click must move to its own target, press once, and release once.");
    }
}
} // namespace

void test_native_input() {
    test_normalization();
    test_press_and_click_down();
    test_press_rechecks();
    test_press_deadline();
    test_move();
    test_release_and_click_up();
    test_wait_until();
    test_inspect_target();
    test_unknown_click_press_disables_input();
    test_workflow_integration();
}

} // namespace stronghold
