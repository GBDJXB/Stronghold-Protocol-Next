#include "stronghold/click.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <functional>
#include <future>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace stronghold {
namespace {
using test_support::expect;
using test_support::fixture_window;

using Time = ClickMonotonicTime;
constexpr Time ms(Time value) { return value * 10'000; }

class FakeSwipeClock final : public ClickClock {
public:
    std::atomic<Time> time{ms(1000)};
    mutable std::atomic_bool fail_next{false};
    std::function<void()> on_read;

    Time now_100ns() const override {
        if (on_read) on_read();
        if (fail_next.exchange(false)) throw std::runtime_error("Synthetic clock failure.");
        return time.load();
    }
};

class SwipeResumeAuthority final : public ClickResumeAuthority {
public:
    int calls = 0;
    ClickRequestId request_id;
    ClickAuthorizationId authorization_id;

    bool authorize_operator_resume(const ClickRequestId& request,
                                   const ClickAuthorizationId& authorization,
                                   std::string&) override {
        ++calls;
        request_id = request;
        authorization_id = authorization;
        return true;
    }
};

enum class CallKind { inspect, click_down, click_up, step, press, move, wait, release };

struct InputCall {
    CallKind kind;
    Time at;
    std::optional<ClientPoint> point;
    std::uintptr_t submission;
    Time deadline;
    Time frozen_step;
    Time press_by;
};

enum class Wake { on_time, early, late, failed, stopped, reached_with_stop };
struct WaitReply {
    Wake wake = Wake::on_time;
    Time offset = 0;
};

class RecordingSwipeInput final : public ClickInput, public SwipeInput {
public:
    RecordingSwipeInput(FakeSwipeClock& clock, std::atomic_bool& stop)
        : clock_(clock), stop_(stop) {}

    std::vector<Time> steps{ms(10)};
    InputReport click_press_report{InputOutcome::applied, {}};
    InputReport click_release_report{InputOutcome::applied, {}};
    InputReport press_report{InputOutcome::applied, {}};
    InputReport release_report{InputOutcome::applied, {}};
    std::vector<InputReport> move_reports;
    std::vector<WaitReply> wait_replies;
    Time press_delay = 0;
    Time move_delay = 0;
    Time release_delay = 0;
    bool stop_in_release = false;
    std::optional<CallKind> fail_clock_after;
    std::optional<CallKind> block_at;
    mutable std::atomic_bool entered{false};
    std::atomic_bool unblock{false};
    std::function<Window(const Window&)> inspector = [](const Window& window) { return window; };

    Window inspect_target(const Window& window) override {
        record(CallKind::inspect);
        return inspector(window);
    }
    InputReport press(const ClickSubmission& submission) noexcept override {
        record(CallKind::click_down, submission.point);
        return click_press_report;
    }
    InputReport release(const ClickSubmission& submission) noexcept override {
        record(CallKind::click_up, submission.point);
        return click_release_report;
    }
    Time step_100ns() const noexcept override {
        record(CallKind::step);
        const auto index = step_index_.fetch_add(1);
        return steps[std::min(index, steps.size() - 1)];
    }
    InputReport press(const SwipeSubmission& submission) noexcept override {
        record(CallKind::press, submission.transition.path.start, &submission);
        clock_.time += press_delay;
        return press_report;
    }
    InputReport move(const SwipeSubmission& submission, ClientPoint point) noexcept override {
        record(CallKind::move, point, &submission);
        clock_.time += move_delay;
        const auto index = move_index_.fetch_add(1);
        if (index < move_reports.size()) return move_reports[index];
        return {InputOutcome::applied, {}};
    }
    InputReport release(const SwipeSubmission& submission) noexcept override {
        record(CallKind::release, std::nullopt, &submission);
        clock_.time += release_delay;
        if (stop_in_release) stop_ = true;
        return release_report;
    }
    SwipeWait wait_until(Time deadline, const std::atomic_bool& stop) noexcept override {
        record(CallKind::wait, std::nullopt, nullptr, deadline);
        const auto index = wait_index_.fetch_add(1);
        const auto reply = index < wait_replies.size() ? wait_replies[index] : WaitReply{};
        if (stop.load()) return SwipeWait::stopped;
        switch (reply.wake) {
        case Wake::early:
            clock_.time = std::max(clock_.time.load(), deadline - reply.offset);
            return SwipeWait::reached;
        case Wake::late:
            clock_.time = std::max(clock_.time.load(), deadline + reply.offset);
            return SwipeWait::reached;
        case Wake::failed:
            return SwipeWait::failed;
        case Wake::stopped:
            stop_ = true;
            return SwipeWait::stopped;
        case Wake::reached_with_stop:
            stop_ = true;
            break;
        case Wake::on_time:
            break;
        }
        clock_.time = std::max(clock_.time.load(), deadline);
        return SwipeWait::reached;
    }

    std::vector<InputCall> calls(CallKind kind) const {
        const std::lock_guard lock(log_mutex_);
        std::vector<InputCall> result;
        std::copy_if(log_.begin(), log_.begin() + log_size_, std::back_inserter(result),
                     [kind](const InputCall& call) { return call.kind == kind; });
        return result;
    }
    std::size_t call_count() const {
        const std::lock_guard lock(log_mutex_);
        return log_size_;
    }

private:
    void record(CallKind kind, std::optional<ClientPoint> point = std::nullopt,
                const SwipeSubmission* submission = nullptr, Time deadline = 0) const noexcept {
        {
            const std::lock_guard lock(log_mutex_);
            if (log_size_ == log_.size()) std::abort();
            log_[log_size_++] = {kind, clock_.time.load(), point,
                                 reinterpret_cast<std::uintptr_t>(submission), deadline,
                                 submission ? submission->step_100ns : 0,
                                 submission ? submission->press_by_100ns : 0};
        }
        if (block_at == kind && !entered.exchange(true))
            unblock.wait(false);
        if (fail_clock_after == kind) clock_.fail_next = true;
    }

    FakeSwipeClock& clock_;
    std::atomic_bool& stop_;
    mutable std::atomic_size_t step_index_{0};
    std::atomic_size_t move_index_{0};
    std::atomic_size_t wait_index_{0};
    mutable std::mutex log_mutex_;
    mutable std::array<InputCall, 1024> log_{};
    mutable std::size_t log_size_ = 0;
};

struct SwipeFixture {
    FakeSwipeClock clock;
    std::atomic_bool stop{false};
    RecordingSwipeInput input{clock, stop};
    SwipeResumeAuthority authority;
    ClickWorkflow workflow{input, input, stop, clock, authority};
    Window window = fixture_window();
    ConfirmedClickState source{
        "source", 7, window,
        {{"click", "source", "next", {20, 40, 80, 60}, ClickAction::ordinary}},
        {{"source", "network"}},
        {{"swipe", "source", {10, 10, 131, 31}, {{120, 20}, {20, 20}},
          ShiftView{"from", "to"}}},
        ViewPositionId{"from"},
    };

    SwipeTransition& transition() { return source.swipe_transitions.front(); }
    void seed() {
        const auto result = workflow.observe({"seed", source, clock.time.load() - 1, false});
        expect(result.accepted, "Swipe fixture source state was not accepted.");
    }
    SwipeRequest request(ClickRequestId id = "drag") const {
        return {std::move(id), window, source.id, source.version, "swipe"};
    }
    ClickRequest click_request(ClickRequestId id = "tap") const {
        return {std::move(id), window, source.id, source.version, "click", std::nullopt};
    }
    ClickObservationResult observe(ConfirmedClickState state, bool loading = false) {
        return workflow.observe({"drag", std::move(state), ++clock.time, loading});
    }
};

template <class Result>
void expect_rejected(const Result& result, const char* code, ClickPhase phase) {
    expect(result.code == code, code);
    expect(!result.admitted && !result.submitted, "Rejected input was admitted or submitted.");
    expect(result.phase == phase, "Rejected input reported the wrong workflow phase.");
}

const SwipeTrace& trace_of(const ClickEvent& event) {
    expect(event.swipe.has_value(), "Swipe event omitted its trace.");
    return *event.swipe;
}

void expect_submitted(const SwipeResult& result, const char* code = "ok") {
    expect(result.code == code, code);
    expect(result.admitted && result.submitted && result.event.admitted && result.event.submitted &&
               result.phase == ClickPhase::pending_confirmation,
           "Completed swipe did not enter confirmation.");
}

void expect_interrupted(const SwipeFixture& fixture, const SwipeResult& result,
                        const char* code, std::string_view interrupt, std::size_t moves) {
    expect(result.code == code, code);
    expect(result.admitted && !result.submitted && result.phase == ClickPhase::paused,
           "Interrupted swipe should be admitted, unsubmitted and paused.");
    const auto status = fixture.workflow.status();
    expect(status.phase == ClickPhase::paused && status.pause_reason == ClickPauseReason::input_interrupted &&
               status.paused_request_id == result.request_id && !status.confirmation_deadline_100ns,
           "Interrupted swipe status did not identify the pause.");
    const auto& trace = trace_of(result.event);
    expect(trace.interrupt_code == interrupt && trace.applied_moves == moves &&
               trace.release == InputOutcome::applied && fixture.input.calls(CallKind::release).size() == 1,
           "Interrupted swipe reported the wrong trace or release count.");
}

void test_swipe_plan() {
    const SwipePath horizontal{{120, 20}, {20, 20}};
    const auto regular = plan_swipe(horizontal, ms(10));
    expect(regular.size() == 20 && regular.front().at_100ns == ms(60) &&
               regular.back().at_100ns == ms(250),
           "Default 10 ms plan must run from 60 to 250 ms in 20 moves.");
    expect(regular.front().point == ClientPoint{115, 20} && regular.back().point == horizontal.end,
           "Reverse horizontal plan must move toward and finish at the endpoint.");
    const auto uneven = plan_swipe(horizontal, ms(13));
    expect(uneven.size() == 16 && uneven.front().at_100ns == ms(63) &&
               uneven[14].at_100ns == ms(245) && uneven.back().at_100ns == ms(250) &&
               uneven.back().point == horizontal.end,
           "Non-integral travel must use a short final step at the exact endpoint.");

    const SwipePath diagonal{{30, 80}, {33, 75}, ms(20)};
    const auto diagonal_plan = plan_swipe(diagonal, ms(10));
    expect(diagonal_plan.size() == 2 && diagonal_plan.front().point == ClientPoint{32, 77} &&
               diagonal_plan.back().point == diagonal.end,
           "Diagonal midpoints must round signed displacements half away from zero.");
    const auto repeated = plan_swipe(diagonal, ms(10));
    expect(std::ranges::equal(diagonal_plan, repeated, [](const SwipeStep& a, const SwipeStep& b) {
               return a.at_100ns == b.at_100ns && a.point == b.point;
           }), "Identical paths and steps must produce identical plans.");

    const SwipePath longest{{2'000'000'000, 0}, {0, 2'000'000'000}, ms(500)};
    const auto bounded = plan_swipe(longest, ms(2));
    expect(bounded.size() == 250 && bounded[124].point == ClientPoint{1'000'000'000, 1'000'000'000} &&
               bounded.back().at_100ns == ms(550) && bounded.back().point == longest.end,
           "The maximum plan must use 250 steps and interpolate without 32-bit overflow.");
}

void test_swipe_admission() {
    struct Case {
        const char* code;
        void (*change)(SwipeFixture&, SwipeRequest&);
        std::size_t step_reads = 0;
    };
    const Case cases[] = {
        {"state_stale", [](auto&, auto& request) { --request.state_version; }},
        {"window_mismatch", [](auto&, auto& request) { ++request.target.hwnd; }},
        {"request_id_invalid", [](auto&, auto& request) { request.request_id = ""; }},
        {"request_id_invalid", [](auto&, auto& request) { request.request_id = "seed"; }},
        {"emergency_stop", [](auto& f, auto&) { f.stop = true; }},
        {"transition_not_allowed", [](auto&, auto& request) { request.transition_id = "missing"; }},
        {"transition_requires_click", [](auto&, auto& request) { request.transition_id = "click"; }},
        {"transition_id_conflict", [](auto& f, auto&) { f.source.transitions[0].id = "swipe"; }},
        {"transition_id_conflict", [](auto& f, auto&) {
             const auto duplicate = f.transition();
             f.source.swipe_transitions.push_back(duplicate);
         }},
        {"transition_state_mismatch", [](auto& f, auto&) { f.transition().source_state = "other"; }},
        {"swipe_path_invalid", [](auto& f, auto&) { f.transition().path.end = f.transition().path.start; }},
        {"swipe_path_invalid", [](auto& f, auto&) { f.transition().path.travel_100ns = ms(20) - 1; }},
        {"swipe_path_invalid", [](auto& f, auto&) { f.transition().path.travel_100ns = ms(500) + 1; }},
        {"swipe_step_invalid", [](auto& f, auto&) { f.input.steps = {ms(2) - 1}; }, 1},
        {"swipe_step_invalid", [](auto& f, auto&) { f.input.steps = {ms(20) + 1}; }, 1},
        {"swipe_region_invalid", [](auto& f, auto&) { f.transition().safe_region = {10, 10, 10, 31}; }, 1},
        {"swipe_region_invalid", [](auto& f, auto&) { f.transition().safe_region.left = -1; }, 1},
        {"swipe_region_invalid", [](auto& f, auto&) { f.transition().safe_region.right = f.window.width + 1; }, 1},
        {"swipe_path_outside_region", [](auto& f, auto&) { f.transition().path.start.x = 131; }, 1},
        {"swipe_path_outside_region", [](auto& f, auto&) { f.transition().path.end.y = 31; }, 1},
        {"paid_action_forbidden", [](auto& f, auto&) {
             f.source.transitions.push_back({"paid", "source", "purchase", {130, 30, 150, 50}, ClickAction::paid});
         }, 1},
        {"swipe_effect_invalid", [](auto& f, auto&) { f.transition().effect = EnterState{""}; }, 1},
        {"swipe_effect_invalid", [](auto& f, auto&) { f.transition().effect = EnterState{f.source.id}; }, 1},
        {"swipe_effect_invalid", [](auto& f, auto&) { f.transition().effect = ShiftView{"", "to"}; }, 1},
        {"swipe_effect_invalid", [](auto& f, auto&) { f.transition().effect = ShiftView{"from", ""}; }, 1},
        {"swipe_effect_invalid", [](auto& f, auto&) { f.transition().effect = ShiftView{"from", "from"}; }, 1},
        {"view_position_unavailable", [](auto& f, auto&) { f.source.view_position.reset(); }, 1},
        {"view_position_mismatch", [](auto& f, auto&) { f.source.view_position = ViewPositionId{"to"}; }, 1},
    };
    for (const auto& test : cases) {
        SwipeFixture fixture;
        auto request = fixture.request();
        test.change(fixture, request);
        fixture.seed();
        expect_rejected(fixture.workflow.swipe(request), test.code, ClickPhase::idle);
        expect(fixture.input.calls(CallKind::step).size() == test.step_reads &&
                   fixture.input.call_count() == test.step_reads,
               "Admission rejection must make only the configured step query, if reached.");
    }
    {
        SwipeFixture fixture;
        expect_rejected(fixture.workflow.swipe(fixture.request()), "state_unavailable", ClickPhase::idle);
        expect(fixture.input.call_count() == 0, "An unseeded workflow touched input.");
    }
    {
        SwipeFixture fixture;
        fixture.source.transitions.push_back({"paid", "source", "purchase", {131, 10, 151, 31}, ClickAction::paid});
        fixture.transition().path.start = {10, 10};
        fixture.seed();
        expect_submitted(fixture.workflow.swipe(fixture.request()));
    }
    {
        SwipeFixture fixture;
        auto request = fixture.click_request();
        request.transition_id = "swipe";
        fixture.seed();
        expect_rejected(fixture.workflow.click(request), "transition_requires_swipe", ClickPhase::idle);
        expect(fixture.input.call_count() == 0, "Click input ran for a swipe-only transition.");
    }
    {
        SwipeFixture fixture;
        fixture.source.transitions[0].id = "swipe";
        auto request = fixture.click_request();
        request.transition_id = "swipe";
        fixture.seed();
        expect_rejected(fixture.workflow.click(request), "transition_id_conflict", ClickPhase::idle);
        expect(fixture.input.call_count() == 0, "Click input ran for a shared transition ID collision.");
    }
    {
        SwipeFixture fixture;
        ClickWorkflow legacy{fixture.input, fixture.stop, fixture.clock};
        ClickWorkflow authorized{fixture.input, fixture.stop, fixture.clock, fixture.authority};
        expect_rejected(legacy.swipe(fixture.request()), "swipe_unavailable", ClickPhase::idle);
        expect_rejected(authorized.swipe(fixture.request()), "swipe_unavailable", ClickPhase::idle);
        expect(fixture.input.call_count() == 0, "A click-only workflow touched input for a swipe.");
    }
    {
        SwipeFixture fixture;
        fixture.input.inspector = [&fixture](const Window& window) {
            fixture.stop = true;
            return window;
        };
        fixture.seed();
        expect_rejected(fixture.workflow.swipe(fixture.request()), "emergency_stop", ClickPhase::idle);
        expect(fixture.input.calls(CallKind::inspect).size() == 1 && fixture.input.call_count() == 2,
               "Stop during target inspection must prevent press and waits.");
        fixture.stop = false;
        fixture.input.inspector = [](Window window) {
            ++window.left;
            return window;
        };
        expect_rejected(fixture.workflow.swipe(fixture.request()), "window_changed", ClickPhase::idle);
        expect(fixture.input.calls(CallKind::inspect).size() == 2 && fixture.input.call_count() == 4,
               "Changed target geometry must prevent press and preserve the request ID.");
        fixture.input.inspector = [](const Window& window) { return window; };
        expect_submitted(fixture.workflow.swipe(fixture.request()));
    }
}

void expect_input_fault(SwipeFixture& fixture) {
    const auto status = fixture.workflow.status();
    expect(status.phase == ClickPhase::paused && status.pause_reason == ClickPauseReason::input_fault,
           "A release fault or uncertain press must latch input_fault.");
    const auto calls = fixture.input.call_count();
    expect_rejected(fixture.workflow.click(fixture.click_request()), "click_faulted", ClickPhase::paused);
    expect_rejected(fixture.workflow.swipe(fixture.request("retry")), "click_faulted", ClickPhase::paused);
    const auto resume = fixture.workflow.resume("operator");
    expect(!resume.authorized && resume.code == "click_faulted" && fixture.authority.calls == 0 &&
               fixture.input.call_count() == calls,
           "A faulted workflow must refuse input and recovery without calling either adapter.");
}

void test_click_input_outcomes() {
    using enum InputOutcome;
    struct Case {
        InputOutcome press;
        InputOutcome release;
        const char* code;
        ClickPhase phase;
        bool submitted;
        bool input_enabled;
        std::size_t releases;
    };
    const Case cases[]{
        {not_applied, applied,     "click_press_failed",   ClickPhase::idle, false, true, 0},
        {not_applied, not_applied, "click_press_failed",   ClickPhase::idle, false, true, 0},
        {not_applied, unknown,     "click_press_failed",   ClickPhase::idle, false, true, 0},
        {unknown,     applied,     "click_press_unknown",  ClickPhase::paused, false, false, 1},
        {unknown,     not_applied, "click_release_failed", ClickPhase::paused, false, false, 1},
        {unknown,     unknown,     "click_release_failed", ClickPhase::paused, false, false, 1},
        {applied,     applied,     "ok",                   ClickPhase::pending_confirmation, true, false, 1},
        {applied,     not_applied, "click_release_failed", ClickPhase::paused, false, false, 1},
        {applied,     unknown,     "click_release_failed", ClickPhase::paused, false, false, 1},
    };
    for (const auto& test : cases) {
        SwipeFixture fixture;
        constexpr std::string_view press_detail = "press_diagnostic";
        constexpr std::string_view release_detail = "release_diagnostic";
        fixture.input.click_press_report = {test.press, test.press == applied ? "" : press_detail};
        fixture.input.click_release_report = {
            test.release, test.release == applied ? "" : release_detail};
        fixture.seed();
        const auto result = fixture.workflow.click(fixture.click_request());
        const auto status = fixture.workflow.status();
        expect(result.code == test.code && result.admitted && result.event.admitted &&
                   result.submitted == test.submitted && result.event.submitted == test.submitted &&
                   result.phase == test.phase && status.phase == test.phase &&
                   status.input_enabled == test.input_enabled &&
                   fixture.input.calls(CallKind::click_down).size() == 1 &&
                   fixture.input.calls(CallKind::click_up).size() == test.releases,
               test.code);
        expect((result.message.find(press_detail) != std::string::npos) == (test.press != applied) &&
                   (result.message.find(release_detail) != std::string::npos) ==
                       (test.releases != 0 && test.release != applied),
               "A click message did not preserve the relevant input diagnostics.");
        if (test.phase == ClickPhase::paused)
            expect_input_fault(fixture);
    }
}

void test_swipe_release_guarantee() {
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.press_report = {InputOutcome::not_applied, "press_failed"};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect(result.code == "swipe_press_failed" && result.admitted && !result.submitted &&
                   result.phase == ClickPhase::idle,
               "Known press failure should be admitted and return to idle without submitting.");
        const auto& trace = trace_of(result.event);
        expect(trace.press == InputOutcome::not_applied && !trace.release && !trace.last_applied_point &&
                   trace.applied_moves == 0 && trace.planned_moves == 20 && trace.interrupt_code.empty() &&
                   fixture.input.calls(CallKind::press).size() == 1 && fixture.input.call_count() == 3,
               "Known press failure must not wait, move or release.");
        expect_rejected(fixture.workflow.swipe(fixture.request()), "request_id_invalid", ClickPhase::idle);
        expect_rejected(fixture.workflow.click(fixture.click_request("drag")), "request_id_invalid", ClickPhase::idle);
        const auto observation = fixture.observe(fixture.source);
        expect(!observation.accepted && observation.code == "no_pending_observation",
               "An admitted swipe ID must be closed to observations as well.");
        expect(fixture.input.call_count() == 3, "Replaying an admitted ID must not touch input.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.press_report = {InputOutcome::unknown, "press_unknown"};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect(result.code == "swipe_press_unknown" && result.admitted && !result.submitted &&
                   result.phase == ClickPhase::paused,
               "Uncertain press should fault after one release attempt.");
        const auto& trace = trace_of(result.event);
        const auto releases = fixture.input.calls(CallKind::release);
        const auto presses = fixture.input.calls(CallKind::press);
        expect(trace.press == InputOutcome::unknown && trace.release == InputOutcome::applied &&
                   trace.applied_moves == 0 && !trace.last_applied_point && trace.interrupt_code.empty() &&
                   releases.size() == 1 && presses.size() == 1 && fixture.input.call_count() == 4 &&
                   releases.front().submission == presses.front().submission,
               "Uncertain press must reuse its submission for exactly one release with no motion.");
        expect_input_fault(fixture);
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.press_report = {InputOutcome::unknown, "press_unknown"};
        fixture.input.release_report = {InputOutcome::not_applied, "release_failed"};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect(result.code == "swipe_release_failed" && result.admitted && !result.submitted &&
                   result.phase == ClickPhase::paused,
               "Release failure must override an uncertain press.");
        expect(fixture.input.calls(CallKind::move).empty() && fixture.input.calls(CallKind::release).size() == 1,
               "An uncertain press with failed release must not move or retry release.");
        expect_input_fault(fixture);
    }
    for (const auto& [report, interrupt] : std::array{
             std::pair{InputReport{InputOutcome::not_applied, "window_changed"}, "window_changed"},
             std::pair{InputReport{InputOutcome::not_applied, {}}, "move_not_applied"},
             std::pair{InputReport{InputOutcome::unknown, {}}, "move_unknown"},
         }) {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.move_reports = {{InputOutcome::applied, {}}, {InputOutcome::applied, {}}, report};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_interrupted(fixture, result, "swipe_interrupted", interrupt, 2);
        const auto moves = fixture.input.calls(CallKind::move);
        expect(moves.size() == 3 && trace_of(result.event).last_applied_point == ClientPoint{110, 20} &&
                   fixture.input.calls(CallKind::inspect).size() == 1,
               "Failed third move must preserve the second point and release without reinspection.");
        expect(fixture.authority.calls == 0, "Interrupted input must never authorize its own recovery.");
    }
    for (const auto outcome : {InputOutcome::not_applied, InputOutcome::unknown}) {
        SwipeFixture fixture;
        fixture.seed();
        if (outcome == InputOutcome::unknown)
            fixture.input.move_reports = {{InputOutcome::unknown, "pointer_conflict"}};
        fixture.input.release_report = {outcome, "release_failed"};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect(result.code == "swipe_release_failed" && result.admitted && !result.submitted &&
                   result.phase == ClickPhase::paused,
               "Release failure must override the gesture result.");
        const auto& trace = trace_of(result.event);
        expect(fixture.input.calls(CallKind::release).size() == 1 && trace.release == outcome &&
                   trace.interrupt_code == (outcome == InputOutcome::unknown ? "pointer_conflict" : ""),
               "Release failure must preserve the original interrupt and must not retry release.");
        expect_input_fault(fixture);
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.fail_clock_after = CallKind::press;
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_interrupted(fixture, result, "swipe_interrupted", "clock_failed", 0);
        expect(fixture.input.calls(CallKind::move).empty(), "A failed press timestamp must prevent movement.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.fail_clock_after = CallKind::release;
        const auto result = fixture.workflow.swipe(fixture.request());
        expect(result.code == "swipe_bookkeeping_failed" && result.admitted && result.submitted &&
                   result.phase == ClickPhase::paused &&
                   fixture.workflow.status().pause_reason == ClickPauseReason::input_interrupted &&
                   fixture.workflow.status().paused_request_id == result.request_id,
               "A failed submission timestamp must pause a gesture whose input was already sent.");
        const auto& trace = trace_of(result.event);
        expect(trace.interrupt_code == "clock_failed" && trace.applied_moves == 20 &&
                   trace.release == InputOutcome::applied && fixture.input.calls(CallKind::release).size() == 1,
               "Bookkeeping failure must report completed input without another release.");
    }
}

void test_swipe_emergency_stop() {
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.clock.on_read = [&] {
            if (fixture.input.calls(CallKind::wait).size() == 4) fixture.stop = true;
        };
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_interrupted(fixture, result, "emergency_stop_during_swipe", "emergency_stop", 2);
        expect(fixture.input.calls(CallKind::move).size() == 2,
               "Stop before a move must prevent that move.");
    }
    struct StopCase {
        std::size_t wait_index;
        std::size_t moves;
        Wake wake;
    };
    for (const auto& test : std::array{
             StopCase{0, 0, Wake::stopped},
             StopCase{3, 2, Wake::reached_with_stop},
             StopCase{21, 20, Wake::stopped},
         }) {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.wait_replies.resize(test.wait_index + 1);
        fixture.input.wait_replies.back() = {test.wake, 0};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_interrupted(fixture, result, "emergency_stop_during_swipe", "emergency_stop", test.moves);
        expect(fixture.input.calls(CallKind::move).size() == test.moves &&
                   fixture.input.calls(CallKind::wait).size() == test.wait_index + 1 && fixture.stop.load(),
               "Stop must end motion and leave the external stop signal set.");
        const auto rejected = fixture.workflow.resume("operator");
        expect(!rejected.authorized && rejected.code == "emergency_stop" && fixture.authority.calls == 0,
               "A latched stop must prevent calling the resume authority.");

        fixture.stop = false;
        auto resume = fixture.workflow.resume("operator");
        expect(resume.authorized && resume.phase == ClickPhase::recovering && fixture.authority.calls == 1 &&
                   fixture.authority.request_id == result.request_id && fixture.authority.authorization_id == "operator",
               "Operator authorization must refer to the interrupted swipe.");
        const auto count = fixture.input.call_count();
        expect_rejected(fixture.workflow.swipe(fixture.request("other")), "recovery_pending", ClickPhase::recovering);
        const auto stale = fixture.workflow.observe({resume.recovery_request_id, fixture.source, fixture.clock.time, false});
        expect(!stale.accepted && stale.code == "recovery_frame_not_after_start",
               "Recovery must require a frame captured after authorization.");
        const auto fresh = fixture.workflow.observe({resume.recovery_request_id, fixture.source, ++fixture.clock.time, false});
        expect(fresh.accepted && fresh.code == "recovered" && fixture.workflow.phase() == ClickPhase::idle &&
                   fixture.input.call_count() == count,
               "Fresh recovery evidence must unlock input without replaying the swipe.");
        expect_rejected(fixture.workflow.swipe(fixture.request()), "request_id_invalid", ClickPhase::idle);
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.stop_in_release = true;
        expect_submitted(fixture.workflow.swipe(fixture.request()), "emergency_stop_after_swipe");
        expect(fixture.input.calls(CallKind::release).size() == 1 && fixture.stop.load() &&
                   fixture.workflow.status().should_stop_automatic_decisions,
               "Stop during the applied release must leave confirmation pending and halt decisions.");
    }
}

void test_swipe_press_deadline() {
    for (const bool with_deadline : {false, true}) {
        SwipeFixture fixture;
        fixture.seed();
        auto request = fixture.request();
        if (with_deadline) request.press_by_100ns = ms(1200);
        const auto expected = with_deadline ? ms(1200) : std::numeric_limits<Time>::max();
        expect_submitted(fixture.workflow.swipe(request));
        const auto presses = fixture.input.calls(CallKind::press);
        expect(presses.size() == 1 && presses.front().press_by == expected,
               "The press must receive the request deadline or the default of no limit.");
    }
}

void test_swipe_timing() {
    for (const auto step : {ms(10), ms(13)}) {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.steps = {step, ms(2)};
        fixture.input.press_delay = ms(3);
        fixture.input.move_delay = ms(1);
        fixture.input.release_delay = ms(2);
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_submitted(result);
        const auto presses = fixture.input.calls(CallKind::press);
        const auto moves = fixture.input.calls(CallKind::move);
        const auto releases = fixture.input.calls(CallKind::release);
        const auto waits = fixture.input.calls(CallKind::wait);
        const std::size_t count = step == ms(10) ? 20 : 16;
        expect(presses.size() == 1 && releases.size() == 1 && moves.size() == count &&
                   fixture.input.calls(CallKind::step).size() == 1 && waits.size() == count + 2,
               "Normal execution must freeze the step and wait once per hold or move.");
        const auto& press = presses.front();
        const auto& release = releases.front();
        const auto press_applied = press.at + ms(3);
        expect(waits.front().deadline == press_applied + ms(50) &&
                   moves.front().at == press_applied + ms(50) + step &&
                   moves.back().at == press_applied + ms(250) &&
                   release.at == moves.back().at + ms(21) &&
                   result.event.submitted_at_100ns == release.at + ms(2),
               "Input and submission timing must be relative to the completed adapter calls.");
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const auto deadline = press_applied + ms(50) + std::min((i + 1) * step, ms(200));
            expect(moves[i].at == deadline && waits[i + 1].deadline == deadline &&
                       moves[i].submission == press.submission && moves[i].frozen_step == step,
                   "Move must use the frozen submission at its absolute deadline.");
        }
        expect(press.submission != 0 && release.submission == press.submission &&
                   press.frozen_step == step && release.frozen_step == step &&
                   waits.back().deadline == release.at && !release.point,
               "Release must use the same submission at the end-hold deadline without movement.");
        const auto& trace = trace_of(result.event);
        expect(trace.transition_id == "swipe" && trace.planned_moves == count &&
                   trace.applied_moves == count && trace.skipped_moves == 0 &&
                   trace.last_applied_point == ClientPoint{20, 20} && trace.baseline_view == ViewPositionId{"from"} &&
                   !trace.observed_view && trace.press == InputOutcome::applied &&
                   trace.release == InputOutcome::applied && trace.interrupt_code.empty() &&
                   result.event.expected_state_id == "source",
               "Successful gesture trace must carry plan, delivery, effect and baseline facts.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.wait_replies.resize(23);
        fixture.input.wait_replies[1] = {Wake::early, ms(1)};
        fixture.input.wait_replies[22] = {Wake::early, ms(1)};
        expect_submitted(fixture.workflow.swipe(fixture.request()));
        const auto waits = fixture.input.calls(CallKind::wait);
        const auto moves = fixture.input.calls(CallKind::move);
        expect(waits.size() == 24 && moves.size() == 20 &&
                   waits[1].deadline == waits[2].deadline && moves.front().at == waits[1].deadline &&
                   waits[22].deadline == waits[23].deadline &&
                   fixture.input.calls(CallKind::release).front().at == waits[22].deadline,
               "Early ticks must re-wait the same move and end-hold deadlines.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.wait_replies = {{}, {Wake::late, ms(50)}};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_submitted(result);
        const auto moves = fixture.input.calls(CallKind::move);
        const auto& trace = trace_of(result.event);
        expect(moves.size() == 15 && moves.front().point == ClientPoint{90, 20} &&
                   moves.front().at == ms(1110) && moves[1].at == ms(1120) &&
                   trace.skipped_moves == 5 && trace.applied_moves == 15 &&
                   trace.last_applied_point == ClientPoint{20, 20},
               "Exactly 50 ms late must send only the latest due point and report skipped steps.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.wait_replies = {{}, {Wake::late, ms(50) + 1}};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_interrupted(fixture, result, "swipe_interrupted", "late_step", 0);
        expect(fixture.input.calls(CallKind::move).empty(), "A move outside the late budget must not be sent.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.wait_replies.resize(22);
        fixture.input.wait_replies.back() = {Wake::late, ms(51)};
        expect_submitted(fixture.workflow.swipe(fixture.request()));
        expect(fixture.input.calls(CallKind::release).front().at == ms(1321),
               "End-hold waiting must not use the movement lateness budget.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        fixture.input.wait_replies = {{}, {Wake::failed}};
        const auto result = fixture.workflow.swipe(fixture.request());
        expect_interrupted(fixture, result, "swipe_interrupted", "wait_failed", 0);
        expect(fixture.input.calls(CallKind::move).empty(), "A failed wait must prevent movement.");
    }
}

struct ConcurrentProbe {
    ClickWorkflowStatus status;
    ClickResult click;
    SwipeResult swipe;
    ClickObservationResult observation;
    ClickDeadlineResult poll;
};

template <class Execute>
void expect_input_claim(SwipeFixture& fixture, CallKind blocked_call, Execute execute) {
    using namespace std::chrono_literals;
    fixture.input.block_at = blocked_call;
    auto executing = std::async(std::launch::async, execute);
    const auto limit = std::chrono::steady_clock::now() + 2s;
    while (!fixture.input.entered && std::chrono::steady_clock::now() < limit &&
           executing.wait_for(0ms) != std::future_status::ready)
        std::this_thread::yield();
    const bool entered = fixture.input.entered.load();
    const auto before = fixture.input.call_count();
    auto probe = std::async(std::launch::async, [&fixture] {
        auto changed = fixture.source;
        ++changed.version;
        return ConcurrentProbe{
            fixture.workflow.status(),
            fixture.workflow.click(fixture.click_request("overlap-tap")),
            fixture.workflow.swipe(fixture.request("overlap-drag")),
            fixture.workflow.observe({"overlap-frame", std::move(changed), fixture.clock.time, false}),
            fixture.workflow.poll(),
        };
    });
    const bool responsive = probe.wait_for(2s) == std::future_status::ready;
    const auto after = fixture.input.call_count();
    fixture.input.unblock = true;
    fixture.input.unblock.notify_all();
    const auto competing = probe.get();
    const auto result = executing.get();
    expect(entered && responsive && before == after,
           "Competing workflow calls must return while the adapter is still blocked and must not touch input.");
    expect(competing.status.phase == ClickPhase::executing &&
               competing.poll.phase == ClickPhase::executing && !competing.poll.timed_out &&
               competing.observation.code == "click_busy" && !competing.observation.accepted &&
               competing.observation.phase == ClickPhase::executing,
           "The shared execution claim must remain visible during blocked adapter calls.");
    expect_rejected(competing.click, "click_busy", ClickPhase::executing);
    expect_rejected(competing.swipe, "click_busy", ClickPhase::executing);
    expect(result.code == "ok" && result.admitted && result.submitted,
           "Overlapping requests and observations must not disturb the admitted input.");
}

void expect_confirmation_claim(SwipeFixture& fixture) {
    const auto calls = fixture.input.call_count();
    expect(fixture.workflow.status().phase == ClickPhase::pending_confirmation,
           "The submitted action must retain the shared confirmation claim.");
    expect_rejected(fixture.workflow.click(fixture.click_request("pending-tap")),
                    "confirmation_pending", ClickPhase::pending_confirmation);
    expect_rejected(fixture.workflow.swipe(fixture.request("pending-drag")),
                    "confirmation_pending", ClickPhase::pending_confirmation);
    expect(fixture.input.call_count() == calls, "Pending confirmation must block both input entry points.");
}

void test_swipe_mutual_exclusion() {
    for (const auto kind : {CallKind::inspect, CallKind::press, CallKind::move, CallKind::release}) {
        SwipeFixture fixture;
        fixture.seed();
        expect_input_claim(fixture, kind, [&fixture] { return fixture.workflow.swipe(fixture.request()); });
        expect_confirmation_claim(fixture);
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        expect_input_claim(fixture, CallKind::click_down, [&fixture] {
            return fixture.workflow.click(fixture.click_request());
        });
        expect_confirmation_claim(fixture);
    }
}

void expect_waiting(const ClickObservationResult& result, const char* code) {
    expect(result.code == code && result.accepted && result.waiting && !result.settled &&
               result.phase == ClickPhase::pending_confirmation,
           code);
}

void test_swipe_confirmation() {
    {
        SwipeFixture fixture;
        fixture.seed();
        const auto submitted = fixture.workflow.swipe(fixture.request());
        expect_submitted(submitted);
        expect(fixture.workflow.status().confirmation_deadline_100ns ==
                   submitted.event.submitted_at_100ns + ms(5000),
               "The confirmation deadline must start at the applied release timestamp.");
        auto frame = fixture.source;
        frame.id = "";
        expect_waiting(fixture.observe(frame, true), "bottom_loading");
        const auto invalid = fixture.observe(frame);
        expect(invalid.code == "observation_state_invalid" && !invalid.accepted &&
                   invalid.phase == ClickPhase::pending_confirmation,
               "Non-loading observations must supply a state ID.");

        frame = fixture.source;
        ++frame.version;
        frame.swipe_transitions.front().effect = ShiftView{"from", "changed-target"};
        const auto same_time = fixture.workflow.observe({"drag", frame, fixture.clock.time, false});
        expect_waiting(same_time, "source_state");
        frame.view_position.reset();
        expect_waiting(fixture.observe(frame), "source_state");
        frame.view_position = ViewPositionId{"to"};
        const auto confirmed = fixture.observe(frame);
        expect(confirmed.code == "confirmed" && confirmed.accepted && confirmed.settled &&
                   !confirmed.paused && confirmed.phase == ClickPhase::idle,
               "Only the original target view should confirm the same-state swipe.");
        const auto& trace = trace_of(confirmed.event);
        expect(trace.baseline_view == ViewPositionId{"from"} && trace.observed_view == ViewPositionId{"to"} &&
                   trace.planned_moves == 20 && trace.applied_moves == 20 &&
                   confirmed.event.request_id == submitted.request_id &&
                   confirmed.event.submitted_at_100ns == submitted.event.submitted_at_100ns,
               "Confirmation must preserve the admitted and dispatched swipe evidence.");
        const auto before = fixture.input.call_count();
        expect_rejected(fixture.workflow.swipe(fixture.request()), "request_id_invalid", ClickPhase::idle);
        expect_rejected(fixture.workflow.click(fixture.click_request("drag")), "request_id_invalid", ClickPhase::idle);
        expect(fixture.input.call_count() == before, "Confirmed swipe ID must stay closed across entry points.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        const auto submitted = fixture.workflow.swipe(fixture.request());
        expect_submitted(submitted);
        auto frame = fixture.source;
        frame.view_position = ViewPositionId{"to"};
        const auto at_release = fixture.workflow.observe({"drag", frame, submitted.event.submitted_at_100ns, false});
        expect(at_release.code == "observation_not_after_submission" && !at_release.accepted &&
                   at_release.phase == ClickPhase::pending_confirmation,
               "A frame at the submission timestamp must not confirm.");
        const auto future = fixture.workflow.observe({"drag", frame, fixture.clock.time + 2, false});
        expect(future.code == "observation_time_in_future" && !future.accepted &&
                   future.phase == ClickPhase::pending_confirmation,
               "A future frame must not confirm.");
        expect(fixture.observe(frame).code == "confirmed", "A fresh frame following rejected times must confirm.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        expect_submitted(fixture.workflow.swipe(fixture.request()));
        auto frame = fixture.source;
        frame.view_position = ViewPositionId{"third"};
        const auto result = fixture.observe(frame);
        expect(result.code == "unexpected_state" && result.accepted && result.settled && result.paused &&
                   fixture.workflow.status().pause_reason == ClickPauseReason::unexpected_state &&
                   trace_of(result.event).observed_view == ViewPositionId{"third"},
               "An unrelated known view in the same state must settle the swipe as unexpected.");
        const auto before = fixture.input.call_count();
        expect_rejected(fixture.workflow.swipe(fixture.request("other")), "workflow_paused", ClickPhase::paused);
        expect(fixture.input.call_count() == before && fixture.authority.calls == 0,
               "An unexpected view must prevent further input and leave recovery to the operator.");
    }
    for (const bool enter_state : {false, true}) {
        for (const bool trusted_edge : {false, true}) {
            SwipeFixture fixture;
            if (enter_state) fixture.transition().effect = EnterState{"next"};
            if (!trusted_edge) fixture.source.network_outcomes.front().source_state = "unrelated";
            fixture.seed();
            expect_submitted(fixture.workflow.swipe(fixture.request()));
            auto frame = fixture.source;
            frame.id = "network";
            ++frame.version;
            frame.network_outcomes = {{"source", "network"}};
            frame.view_position = ViewPositionId{"to"};
            const auto result = fixture.observe(frame);
            expect(result.code == (trusted_edge ? "network_outcome" : "unexpected_state") &&
                       result.accepted && result.settled && result.paused == !trusted_edge &&
                       trace_of(result.event).transition_id == "swipe",
                   "Only an exact network edge frozen at swipe admission can classify another state as network.");
        }
    }
    {
        SwipeFixture fixture;
        fixture.transition().effect = EnterState{"next"};
        fixture.seed();
        const auto submitted = fixture.workflow.swipe(fixture.request());
        expect_submitted(submitted);
        expect(submitted.event.expected_state_id == "next", "EnterState must record its target state.");
        auto frame = fixture.source;
        frame.view_position = ViewPositionId{"to"};
        expect_waiting(fixture.observe(frame), "source_state");
        frame.id = "next";
        frame.view_position.reset();
        const auto result = fixture.observe(frame);
        expect(result.code == "confirmed" && result.accepted && result.settled &&
                   result.phase == ClickPhase::idle && trace_of(result.event).transition_id == "swipe",
               "EnterState must confirm the target state even with no known view.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        const auto submitted = fixture.workflow.swipe(fixture.request());
        expect_submitted(submitted);
        fixture.clock.time = submitted.event.submitted_at_100ns + ms(5000) - 1;
        expect(!fixture.workflow.poll().timed_out, "Pending swipe must not settle before its deadline.");
        ++fixture.clock.time;
        const auto calls = fixture.input.call_count();
        const auto timeout = fixture.workflow.click(fixture.click_request());
        expect_rejected(timeout, "workflow_timed_out", ClickPhase::paused);
        expect(timeout.workflow_event && timeout.workflow_event->request_id == submitted.request_id &&
                   trace_of(*timeout.workflow_event).applied_moves == 20 &&
                   fixture.workflow.status().pause_reason == ClickPauseReason::observation_timeout,
               "Click must settle an expired swipe and include its original trace.");
        const auto later = fixture.workflow.swipe(fixture.request("other"));
        expect_rejected(later, "workflow_paused", ClickPhase::paused);
        expect(!later.workflow_event && !fixture.workflow.poll().timed_out && fixture.input.call_count() == calls,
               "The shared swipe timeout must be reported by only one call.");
    }
    {
        SwipeFixture fixture;
        fixture.seed();
        const auto click = fixture.workflow.click(fixture.click_request());
        expect(click.submitted, "Click deadline fixture failed to submit.");
        fixture.clock.time = click.event.submitted_at_100ns + ms(5000);
        const auto calls = fixture.input.call_count();
        const auto timeout = fixture.workflow.swipe(fixture.request());
        expect_rejected(timeout, "workflow_timed_out", ClickPhase::paused);
        expect(timeout.workflow_event && timeout.workflow_event->request_id == click.request_id &&
                   !timeout.workflow_event->swipe && !fixture.workflow.poll().timed_out &&
                   fixture.input.call_count() == calls,
               "Swipe must settle an expired click only once and preserve the click event.");
    }
}
} // namespace

void test_swipe_workflow() {
    test_click_input_outcomes();
    test_swipe_plan();
    test_swipe_admission();
    test_swipe_release_guarantee();
    test_swipe_emergency_stop();
    test_swipe_press_deadline();
    test_swipe_timing();
    test_swipe_mutual_exclusion();
    test_swipe_confirmation();
}

} // namespace stronghold
