#include "stronghold/click.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <atomic>
#include <functional>
#include <future>
#include <limits>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace stronghold {
using test_support::expect;
using test_support::fixture_window;

template <class From, class To>
inline constexpr bool id_types_are_disjoint =
    !std::is_convertible_v<From, To> &&
    !std::is_constructible_v<To, From> &&
    !std::is_assignable_v<To&, From>;

static_assert(id_types_are_disjoint<ClickRequestId, ClickStateId>);
static_assert(id_types_are_disjoint<ClickStateId, ClickRequestId>);
static_assert(id_types_are_disjoint<ClickRequestId, ClickTransitionId>);
static_assert(id_types_are_disjoint<ClickTransitionId, ClickRequestId>);
static_assert(id_types_are_disjoint<ClickRequestId, ClickAuthorizationId>);
static_assert(id_types_are_disjoint<ClickAuthorizationId, ClickRequestId>);
static_assert(id_types_are_disjoint<ClickStateId, ClickTransitionId>);
static_assert(id_types_are_disjoint<ClickTransitionId, ClickStateId>);
static_assert(id_types_are_disjoint<ClickStateId, ClickAuthorizationId>);
static_assert(id_types_are_disjoint<ClickAuthorizationId, ClickStateId>);
static_assert(id_types_are_disjoint<ClickTransitionId, ClickAuthorizationId>);
static_assert(id_types_are_disjoint<ClickAuthorizationId, ClickTransitionId>);

namespace {
struct RecordedClick {
    bool down = false;
    ClickSubmission submission;
};
class RecordingClickInput final : public ClickInput {
public:
    std::vector<RecordedClick> calls;
    const ClickSubmission* active_submission_ = nullptr;
    bool reused_submission_pair = false;
    std::function<Window(const Window&)> inspector = [](const Window& window) {
        return window;
    };
    int inspections = 0;

    Window inspect_target(const Window& window) override {
        ++inspections;
        return inspector(window);
    }
    InputReport press(const ClickSubmission& submission) noexcept override {
        active_submission_ = &submission;
        calls.push_back({true, submission});
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission& submission) noexcept override {
        reused_submission_pair = active_submission_ == &submission;
        active_submission_ = nullptr;
        calls.push_back({false, submission});
        return {InputOutcome::applied, {}};
    }
};
class FakeClickClock final : public ClickClock {
public:
    explicit FakeClickClock(ClickMonotonicTime now) : now_(now) {}

    ClickMonotonicTime now_100ns() const override {
        if (reads_before_failure_) {
            if (*reads_before_failure_ == 0) {
                reads_before_failure_.reset();
                throw 1;
            }
            --*reads_before_failure_;
        }
        return now_;
    }
    void set(ClickMonotonicTime now) {
        now_ = now;
    }
    void fail_after(unsigned successful_reads) {
        reads_before_failure_ = successful_reads;
    }

private:
    ClickMonotonicTime now_;
    mutable std::optional<unsigned> reads_before_failure_;
};

class ReleaseTimestampClickInput final : public ClickInput {
public:
    explicit ReleaseTimestampClickInput(FakeClickClock& clock) : clock_(clock) {}

    Window inspect_target(const Window& window) override {
        return window;
    }
    InputReport press(const ClickSubmission&) noexcept override {
        clock_.set(1250);
        ++downs;
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        clock_.set(1750);
        ++ups;
        return {InputOutcome::applied, {}};
    }

    std::atomic<int> downs{0};
    std::atomic<int> ups{0};

private:
    FakeClickClock& clock_;
};

class FakeResumeAuthority final : public ClickResumeAuthority {
public:
    ClickRequestId expected_request_id;
    ClickAuthorizationId expected_authorization_id;
    std::string denial;
    int calls = 0;

    bool authorize_operator_resume(const ClickRequestId& timeout_request_id,
                                   const ClickAuthorizationId& authorization_id,
                                   std::string& reason) override {
        ++calls;
        if (timeout_request_id != expected_request_id ||
            authorization_id != expected_authorization_id) {
            reason = denial.empty() ? "Synthetic operator authorization mismatch." : denial;
            return false;
        }
        return true;
    }
};

class BlockingResumeAuthority final : public ClickResumeAuthority {
public:
    std::atomic_bool entered{false};
    std::atomic_bool release{false};

    bool authorize_operator_resume(const ClickRequestId&,
                                   const ClickAuthorizationId&,
                                   std::string&) override {
        entered = true;
        while (!release.load())
            std::this_thread::yield();
        return true;
    }
};

class BlockingClickInput final : public ClickInput {
public:
    std::atomic_bool down_entered{false};
    std::atomic_bool release_down{false};
    std::atomic<int> downs{0};
    std::atomic<int> ups{0};

    Window inspect_target(const Window& window) override {
        return window;
    }
    InputReport press(const ClickSubmission&) noexcept override {
        ++downs;
        down_entered = true;
        while (!release_down.load()) std::this_thread::yield();
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        ++ups;
        return {InputOutcome::applied, {}};
    }
};
class BlockingInspectionClickInput final : public ClickInput {
public:
    std::atomic_bool inspect_entered{false};
    std::atomic_bool release_inspection{false};
    std::atomic<int> downs{0};
    std::atomic<int> ups{0};

    Window inspect_target(const Window& window) override {
        inspect_entered = true;
        while (!release_inspection.load())
            std::this_thread::yield();
        return window;
    }
    InputReport press(const ClickSubmission&) noexcept override {
        ++downs;
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        ++ups;
        return {InputOutcome::applied, {}};
    }
};
class EmptyReleaseFailureClickInput final : public ClickInput {
public:
    std::atomic<int> downs{0};
    std::atomic<int> ups{0};

    Window inspect_target(const Window& window) override {
        return window;
    }
    InputReport press(const ClickSubmission&) noexcept override {
        ++downs;
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        ++ups;
        return {InputOutcome::not_applied, {}};
    }
};
class StopDuringDownClickInput final : public ClickInput {
public:
    explicit StopDuringDownClickInput(std::atomic_bool& stop) : stop_(stop) {}
    std::atomic<int> downs{0};
    std::atomic<int> ups{0};

    Window inspect_target(const Window& window) override {
        return window;
    }
    InputReport press(const ClickSubmission&) noexcept override {
        ++downs;
        stop_ = true;
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        ++ups;
        return {InputOutcome::applied, {}};
    }

private:
    std::atomic_bool& stop_;
};
class PressFailureClickInput final : public ClickInput {
public:
    std::atomic<int> downs{0};
    std::atomic<int> ups{0};

    Window inspect_target(const Window& window) override {
        return window;
    }
    InputReport press(const ClickSubmission&) noexcept override {
        if (++downs == 1) return {InputOutcome::not_applied, {}};
        return {InputOutcome::applied, {}};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        ++ups;
        return {InputOutcome::applied, {}};
    }
};

ClickObservationResult observe_current_state(ClickWorkflow& workflow,
                                             const ConfirmedClickState& state,
                                             ClickMonotonicTime captured_at,
                                             const std::string& observation_id) {
    return workflow.observe({observation_id, state, captured_at, false});
}
ClickObservationResult observe_at(FakeClickClock& clock, ClickWorkflow& workflow,
                                  ClickObservation observation) {
    if (observation.captured_at_100ns > clock.now_100ns())
        clock.set(observation.captured_at_100ns);
    return workflow.observe(std::move(observation));
}
}

namespace {

ConfirmedClickState synthetic_source_state(const Window& window,
                                           std::uint64_t version = 7) {
    return {
        "synthetic-state-a",
        version,
        window,
        {{"synthetic-transition-a", "synthetic-state-a", "synthetic-state-b",
          {20, 10, 61, 31}, ClickAction::ordinary}},
    };
}

struct SyntheticClickFixture {
    Window window;
    ConfirmedClickState source;
    ConfirmedClickState target;
};

SyntheticClickFixture make_click_fixture() {
    auto window = fixture_window();
    auto source = synthetic_source_state(window);
    auto target = source;
    target.id = "synthetic-state-b";
    target.version = 8;
    target.transitions.clear();
    return {std::move(window), std::move(source), std::move(target)};
}

ClickRequest synthetic_request_for(const Window& window, ClickRequestId request_id,
                                   std::uint64_t state_version = 7,
                                   std::optional<ClientPoint> point = std::nullopt,
                                   ClickTransitionId transition_id = "synthetic-transition-a") {
    return {
        std::move(request_id),
        window,
        "synthetic-state-a",
        state_version,
        std::move(transition_id),
        point,
    };
}

void test_click_rejects_unconfirmable_targets() {
    auto fixture = make_click_fixture();
    fixture.source.transitions.push_back(
        {"empty-target", fixture.source.id, {}, {20, 10, 61, 31}});
    fixture.source.transitions.push_back(
        {"self-target", fixture.source.id, fixture.source.id, {20, 10, 61, 31}});
    FakeClickClock clock(100);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    ClickWorkflow workflow(input, stop, clock);
    expect(observe_current_state(workflow, fixture.source, 100, "seed").accepted,
           "The target validation fixture was not accepted.");

    for (const auto* id : {"empty-target", "self-target"}) {
        const auto result = workflow.click(synthetic_request_for(fixture.window, id, 7, {}, id));
        expect(result.code == "transition_target_invalid" &&
                   !result.admitted && !result.submitted &&
                   result.phase == ClickPhase::idle && workflow.phase() == ClickPhase::idle &&
                   input.inspections == 0 && input.calls.empty(),
               "An unconfirmable target advanced the click workflow.");
    }
    expect(workflow.click(synthetic_request_for(fixture.window, "valid-target")).submitted &&
               input.inspections == 1 && input.calls.size() == 2,
           "Invalid targets blocked a subsequent valid click.");
}

void test_early_rejection_event_facts() {
    const auto window = fixture_window();
    const auto source = synthetic_source_state(window);
    FakeClickClock clock(100);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    ClickWorkflow workflow(input, stop, clock);
    expect(observe_current_state(workflow, source, 100, "event-facts-seed").code ==
               "state_updated",
           "The rejection-log fixture state was not observed.");

    const auto stale_result = workflow.click(synthetic_request_for(
        window, "synthetic-stale-event", 6, ClientPoint{25, 12}));
    expect(stale_result.code == "state_stale" &&
               stale_result.event.point == ClientPoint{25, 12},
           "A stale request lost its explicit point from the rejection event.");

    auto wrong_window = synthetic_request_for(
        window, "synthetic-window-event", 7, ClientPoint{26, 13});
    wrong_window.target.hwnd = 999;
    const auto window_result = workflow.click(wrong_window);
    expect(window_result.code == "window_mismatch" &&
               window_result.event.point == ClientPoint{26, 13},
           "A window rejection lost its explicit point from the rejection event.");

    const auto transition_result = workflow.click(synthetic_request_for(
        window, "synthetic-transition-event", 7, ClientPoint{27, 14},
        "synthetic-transition-missing"));
    expect(transition_result.code == "transition_not_allowed" &&
               transition_result.event.point == ClientPoint{27, 14},
           "An invalid-transition rejection lost its explicit point.");
    expect(input.calls.empty(), "An early-rejected request reached the input sink.");
}

void test_current_state_value_version_uses_capture_time() {
    const auto fixture = make_click_fixture();
    FakeClickClock clock(100);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    ClickWorkflow workflow(input, stop, clock);

    const auto initial = observe_current_state(
        workflow, fixture.source, 100, "value-version-seed");
    const auto unchanged = observe_at(clock, workflow, {
        "value-version-unchanged", fixture.source, 101, false
    });
    const auto stale = observe_at(clock, workflow, {
        "value-version-stale", fixture.source, 101, false
    });
    expect(initial.accepted && initial.code == "state_updated" &&
               unchanged.accepted && unchanged.code == "state_updated",
           "Same-version current-state frames with newer capture times were not accepted.");
    expect(!stale.accepted && stale.code == "observation_stale_time",
           "A current-state frame with a non-increasing capture time was not rejected.");

    const auto click = workflow.click(
        synthetic_request_for(fixture.window, "value-version-click", 7));
    expect(click.admitted && click.submitted,
           "A click request using the unchanged current value version was not admitted.");
}

void test_client_bounds_and_invalid_transition_region() {
    const auto window = fixture_window();
    const auto source = synthetic_source_state(window);
    FakeClickClock clock(200);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    ClickWorkflow workflow(input, stop, clock);
    expect(observe_current_state(workflow, source, 200, "bounds-seed").code ==
               "state_updated",
           "The client-bound fixture state was not observed.");

    const auto x_edge = workflow.click(synthetic_request_for(
        window, "synthetic-x-equals-width", 7, ClientPoint{window.width, 12}));
    const auto y_edge = workflow.click(synthetic_request_for(
        window, "synthetic-y-equals-height", 7, ClientPoint{25, window.height}));
    expect(x_edge.code == "coordinate_outside_client" &&
               x_edge.event.point == ClientPoint{window.width, 12} &&
               y_edge.code == "coordinate_outside_client" &&
               y_edge.event.point == ClientPoint{25, window.height},
           "The half-open client boundary admitted an edge coordinate.");
    expect(input.calls.empty(), "A client-bound edge coordinate reached input.");

    auto invalid_region = synthetic_source_state(window, 8);
    invalid_region.transitions.front().allowed_region = {20, 10, 20, 31};
    clock.set(201);
    expect(observe_current_state(
               workflow, invalid_region, 201, "invalid-region-seed").code ==
               "state_updated",
           "The invalid-region fixture state was not observed.");
    const auto invalid = workflow.click(synthetic_request_for(
        window, "synthetic-invalid-region", 8, ClientPoint{25, 12}));
    expect(invalid.code == "transition_region_invalid" &&
               invalid.event.point == ClientPoint{25, 12},
           "An empty transition rectangle was not rejected with its point.");
    expect(input.calls.empty(), "An invalid transition rectangle reached input.");
}

void test_recovery_requires_original_game_window() {
    const auto window = fixture_window();
    const auto source = synthetic_source_state(window);
    FakeResumeAuthority authority;
    authority.expected_request_id = "synthetic-window-recovery";
    authority.expected_authorization_id = "operator-window-token";
    FakeClickClock clock(300);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    ClickWorkflow workflow(input, stop, clock, authority);
    expect(observe_current_state(workflow, source, 300, "window-recovery-seed").code ==
               "state_updated",
           "The recovery-window fixture state was not observed.");
    expect(workflow.click(synthetic_request_for(
               window, "synthetic-window-recovery")).submitted,
           "The recovery-window fixture click was not submitted.");
    clock.set(300 + kClickConfirmationTimeout100ns);
    expect(workflow.poll().timed_out, "The recovery-window fixture did not time out.");
    const auto recovery = workflow.resume("operator-window-token");
    expect(recovery.authorized, "The recovery-window fixture was not authorized.");
    const auto recovery_start = clock.now_100ns();

    auto title_only_change = synthetic_source_state(window, 8);
    title_only_change.window.title = "Other game";
    const auto title_result = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        title_only_change,
        recovery_start + 1,
        false,
    });
    expect(!title_result.accepted &&
               title_result.code == "window_mismatch" &&
               workflow.phase() == ClickPhase::recovering,
           "A title-only change to a non-game window unlocked recovery.");

    auto hidden = synthetic_source_state(window, 8);
    hidden.window.visible = false;
    const auto hidden_result = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        hidden,
        recovery_start + 2,
        false,
    });
    expect(!hidden_result.accepted &&
               hidden_result.code == "window_not_visible" &&
               workflow.phase() == ClickPhase::recovering,
           "An unusable original target unlocked recovery.");

    const auto recovered = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        synthetic_source_state(window, 8),
        recovery_start + 3,
        false,
    });
    expect(recovered.accepted && recovered.code == "recovered",
           "Rejecting invalid recovery frames left the valid target unrecoverable.");
}

void test_timeout_and_deadline() {
    const auto fixture = make_click_fixture();
    const auto& click_window = fixture.window;
    const auto synthetic_state = fixture.source;
    auto synthetic_target_state = fixture.target;
    FakeClickClock deadline_clock(1000);
    RecordingClickInput deadline_input;
    std::atomic_bool deadline_stop{false};
    ClickWorkflow deadline_workflow(deadline_input, deadline_stop, deadline_clock);
    expect(observe_current_state(deadline_workflow, synthetic_state, 1000, "deadline-seed").code ==
               "state_updated",
           "The initial deadline fixture state was not observed.");
    const auto deadline_submission = deadline_workflow.click({
        "synthetic-deadline",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(deadline_submission.submitted, "The deadline fixture click was not submitted.");
    deadline_clock.set(1000 + kClickConfirmationTimeout100ns - 1);
    const auto before_deadline = deadline_workflow.poll();
    expect(!before_deadline.timed_out &&
           before_deadline.phase == ClickPhase::pending_confirmation,
           "The workflow timed out before the five-second deadline.");
    deadline_clock.set(1000 + kClickConfirmationTimeout100ns);
    const auto at_deadline = deadline_workflow.poll();
    expect(at_deadline.timed_out &&
           at_deadline.code == "observation_timeout" &&
           at_deadline.phase == ClickPhase::paused &&
           at_deadline.event.request_id == "synthetic-deadline",
           "The workflow did not time out at the exact deadline with the request ID.");
    const auto after_timeout_status = deadline_workflow.status();
    expect(after_timeout_status.phase == ClickPhase::paused &&
           after_timeout_status.pause_reason == ClickPauseReason::observation_timeout &&
           after_timeout_status.should_stop_observation &&
           after_timeout_status.should_stop_automatic_decisions &&
           !after_timeout_status.input_enabled,
           "Timeout did not publish stop-observation and stop-decision signals.");
    const auto repeated_poll = deadline_workflow.poll();
    expect(!repeated_poll.timed_out &&
           repeated_poll.phase == ClickPhase::paused &&
           deadline_input.calls.size() == 2,
           "A repeated poll settled the timeout more than once.");
    const auto late_deadline_observation = observe_at(deadline_clock, deadline_workflow, {
        "synthetic-deadline",
        synthetic_target_state,
        1000 + kClickConfirmationTimeout100ns,
        false
    });
    expect(!late_deadline_observation.accepted &&
           !late_deadline_observation.settled &&
           late_deadline_observation.code == "workflow_paused",
           "A late observation advanced a timed-out workflow.");

    FakeClickClock late_clock(2000);
    RecordingClickInput late_input;
    std::atomic_bool late_stop{false};
    ClickWorkflow late_workflow(late_input, late_stop, late_clock);
    expect(observe_current_state(late_workflow, synthetic_state, 2000, "late-seed").code ==
               "state_updated",
           "The late-observation fixture state was not observed.");
    expect(late_workflow.click({
        "synthetic-late-deadline",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    }).submitted,
           "The late-observation fixture click was not submitted.");
    late_clock.set(2000 + kClickConfirmationTimeout100ns);
    const auto late_without_poll = late_workflow.observe({
        "synthetic-late-deadline",
        synthetic_target_state,
        2000 + kClickConfirmationTimeout100ns + 1,
        false
    });
    expect(!late_without_poll.accepted &&
           late_without_poll.settled &&
           late_without_poll.paused &&
           late_without_poll.code == "observation_timeout" &&
           late_without_poll.event.request_id == "synthetic-late-deadline",
           "A late observation did not settle as timeout without a prior poll.");
    const auto late_observation_poll = late_workflow.poll();
    expect(!late_observation_poll.timed_out &&
           late_observation_poll.code == "no_pending_observation",
           "A timeout settled by observation was delivered again by a later poll.");

    FakeClickClock admission_clock(3000);
    RecordingClickInput admission_input;
    std::atomic_bool admission_stop{false};
    ClickWorkflow admission_workflow(admission_input, admission_stop, admission_clock);
    expect(observe_current_state(admission_workflow, synthetic_state, 3000, "admission-seed").code ==
               "state_updated",
           "The admission fixture state was not observed.");
    expect(admission_workflow.click({
        "synthetic-admission-deadline",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    }).submitted,
           "The admission fixture click was not submitted.");
    admission_clock.set(3000 + kClickConfirmationTimeout100ns);
    const auto admitted_late = admission_workflow.click({
        "synthetic-after-deadline",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(!admitted_late.admitted &&
           admitted_late.code == "workflow_timed_out" &&
           admitted_late.phase == ClickPhase::paused &&
           admitted_late.event.request_id == "synthetic-after-deadline" &&
           admitted_late.workflow_event.has_value() &&
           admitted_late.workflow_event->request_id == "synthetic-admission-deadline" &&
           admitted_late.workflow_event->outcome == "observation_timeout" &&
           admission_input.calls.size() == 2,
           "Admission did not retain its rejection and settle the original request timeout.");
    const auto admission_timeout_poll = admission_workflow.poll();
    expect(!admission_timeout_poll.timed_out &&
           admission_timeout_poll.code == "no_pending_observation",
           "Admission timeout was delivered again by a later poll.");

}

void test_recovery_and_authorization() {
    const auto fixture = make_click_fixture();
    const auto& click_window = fixture.window;
    const auto synthetic_state = fixture.source;
    auto synthetic_target_state = fixture.target;
    FakeClickClock release_clock(1000);
    ReleaseTimestampClickInput release_timestamp_input(release_clock);
    std::atomic_bool release_stop{false};
    ClickWorkflow release_timestamp_workflow(
        release_timestamp_input, release_stop, release_clock);
    expect(observe_current_state(
               release_timestamp_workflow, synthetic_state, 1000, "release-time-seed").code ==
               "state_updated",
           "The release-time fixture state was not observed.");
    const auto release_timestamp_click = release_timestamp_workflow.click({
        "synthetic-release-time",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(release_timestamp_click.submitted &&
           release_timestamp_click.event.submitted_at_100ns == 1750,
           "The confirmation timer did not start after successful release.");
    const auto release_timestamp_status = release_timestamp_workflow.status();
    expect(release_timestamp_status.confirmation_deadline_100ns ==
               1750 + kClickConfirmationTimeout100ns &&
           release_timestamp_status.next_observation_at_100ns ==
               1750 + kClickObservationInterval100ns,
           "The public status did not expose the five-second deadline and one-second schedule.");

    FakeResumeAuthority recovery_authority;
    recovery_authority.expected_request_id = "synthetic-recovery";
    recovery_authority.expected_authorization_id = "operator-recovery-token";
    FakeClickClock recovery_clock(40000);
    RecordingClickInput recovery_input;
    std::atomic_bool recovery_stop{false};
    ClickWorkflow recovery_workflow(
        recovery_input, recovery_stop, recovery_clock, recovery_authority);
    expect(observe_current_state(
               recovery_workflow, synthetic_state, 40000, "recovery-seed").code == "state_updated",
           "The recovery fixture state was not observed.");
    expect(recovery_workflow.click({
        "synthetic-recovery",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    }).submitted,
           "The recovery fixture click was not submitted.");
    recovery_clock.set(40000 + kClickConfirmationTimeout100ns);
    expect(recovery_workflow.poll().timed_out,
           "The recovery fixture did not time out.");
    const auto denied_recovery = recovery_workflow.resume("wrong-operator-token");
    expect(!denied_recovery.authorized &&
           denied_recovery.code == "operator_resume_denied" &&
           recovery_workflow.phase() == ClickPhase::paused,
           "A wrong operator authorization unlocked recovery.");
    recovery_stop = true;
    const auto stopped_recovery = recovery_workflow.resume("operator-recovery-token");
    expect(!stopped_recovery.authorized &&
           stopped_recovery.code == "emergency_stop" &&
           recovery_workflow.phase() == ClickPhase::paused,
           "Emergency stop did not block operator recovery.");
    recovery_stop = false;
    const auto recovery_start = 40000 + kClickConfirmationTimeout100ns + 100;
    recovery_clock.set(recovery_start);
    const auto authorized_recovery = recovery_workflow.resume("operator-recovery-token");
    expect(authorized_recovery.authorized &&
           authorized_recovery.code == "recovery_observation_required" &&
           authorized_recovery.request_id == "synthetic-recovery" &&
           !authorized_recovery.recovery_request_id.empty() &&
           authorized_recovery.phase == ClickPhase::recovering,
           "Explicit operator authorization did not start fresh recovery observation.");
    const auto recovering_status = recovery_workflow.status();
    expect(!recovering_status.should_stop_observation &&
           recovering_status.should_stop_automatic_decisions &&
           !recovering_status.input_enabled &&
           recovering_status.phase == ClickPhase::recovering,
           "Recovery status did not permit observation while blocking decisions and input.");
    recovery_stop = true;
    const auto stopped_recovery_frame = observe_at(recovery_clock, recovery_workflow, {
        authorized_recovery.recovery_request_id,
        synthetic_state,
        recovery_start + 1,
        false
    });
    expect(!stopped_recovery_frame.accepted &&
           stopped_recovery_frame.code == "emergency_stop" &&
           recovery_workflow.phase() == ClickPhase::recovering &&
           recovery_workflow.status().should_stop_observation,
           "Emergency stop turned on during recovery still permitted an unlocking frame.");
    recovery_stop = false;
    const auto pending_old_frame = observe_at(recovery_clock, recovery_workflow, {
        "synthetic-recovery",
        synthetic_target_state,
        recovery_start + 1,
        false
    });
    expect(!pending_old_frame.accepted &&
           pending_old_frame.code == "recovery_request_mismatch" &&
           recovery_workflow.phase() == ClickPhase::recovering,
           "A frame from the timed-out click revived the workflow during recovery.");

    auto wrong_source_recovery = synthetic_state;
    wrong_source_recovery.version = 8;
    wrong_source_recovery.window.hwnd = 999;
    const auto wrong_source_observation = observe_at(recovery_clock, recovery_workflow, {
        authorized_recovery.recovery_request_id,
        wrong_source_recovery,
        recovery_start + 1,
        false
    });
    expect(!wrong_source_observation.accepted &&
           wrong_source_observation.code == "recovery_window_mismatch",
           "A fresh frame from the wrong window source unlocked recovery.");

    auto fresh_recovered_state = synthetic_state;
    fresh_recovered_state.version = 8;
    const auto stale_capture_observation = observe_at(recovery_clock, recovery_workflow, {
        authorized_recovery.recovery_request_id,
        fresh_recovered_state,
        recovery_start,
        false
    });
    expect(!stale_capture_observation.accepted &&
           stale_capture_observation.code == "recovery_frame_not_after_start",
           "A frame captured at the authorization boundary unlocked recovery.");

    const auto recovered = observe_at(recovery_clock, recovery_workflow, {
        authorized_recovery.recovery_request_id,
        fresh_recovered_state,
        recovery_start + 2,
        false
    });
    expect(recovered.accepted && recovered.settled &&
           recovered.code == "recovered" &&
           recovered.phase == ClickPhase::idle,
           "A fresh trusted frame did not complete recovery.");
    const auto late_recovery_frame = observe_at(recovery_clock, recovery_workflow, {
        authorized_recovery.recovery_request_id,
        synthetic_target_state,
        recovery_start + 3,
        false
    });
    expect(!late_recovery_frame.accepted &&
           late_recovery_frame.code == "no_pending_observation",
           "A late recovery frame or reordered version revived the workflow.");
    recovery_clock.set(recovery_start + 4);
    const auto after_recovery_click = recovery_workflow.click({
        "synthetic-after-recovery",
        click_window,
        "synthetic-state-a",
        8,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(after_recovery_click.submitted &&
           recovery_workflow.phase() == ClickPhase::pending_confirmation,
           "The recovered state could not drive a new decision.");

    BlockingResumeAuthority blocking_resume_authority;
    FakeClickClock blocking_resume_clock(60000);
    RecordingClickInput blocking_resume_input;
    std::atomic_bool blocking_resume_stop{false};
    ClickWorkflow blocking_resume_workflow(
        blocking_resume_input, blocking_resume_stop, blocking_resume_clock,
        blocking_resume_authority);
    expect(observe_current_state(
               blocking_resume_workflow, synthetic_state, 60000, "blocking-resume-seed").code ==
               "state_updated",
           "The blocking-resume fixture state was not observed.");
    expect(blocking_resume_workflow.click({
        "synthetic-blocking-resume",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    }).submitted,
           "The blocking-resume fixture click was not submitted.");
    blocking_resume_clock.set(60000 + kClickConfirmationTimeout100ns);
    expect(blocking_resume_workflow.poll().timed_out,
           "The blocking-resume fixture did not time out.");
    auto blocked_resume = std::async(std::launch::async, [&] {
        return blocking_resume_workflow.resume("blocking-operator-token");
    });
    const auto authorization_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!blocking_resume_authority.entered.load() &&
           std::chrono::steady_clock::now() < authorization_deadline) {
        std::this_thread::yield();
    }
    expect(blocking_resume_authority.entered.load(),
           "The blocking resume fixture did not reach external authorization.");
    auto status_during_authorization = std::async(std::launch::async, [&] {
        return blocking_resume_workflow.status();
    });
    expect(status_during_authorization.wait_for(std::chrono::milliseconds(500)) ==
               std::future_status::ready,
           "A slow external authorization blocked workflow status.");
    const auto status_snapshot = status_during_authorization.get();
    expect(status_snapshot.phase == ClickPhase::paused &&
           status_snapshot.should_stop_observation,
           "Status changed before locked revalidation of the authorization.");
    const auto overlapping_resume = blocking_resume_workflow.resume("second-operator-token");
    expect(!overlapping_resume.authorized &&
           overlapping_resume.code == "operator_resume_busy",
           "A second resume entered external authorization concurrently.");
    blocking_resume_stop = true;
    blocking_resume_authority.release = true;
    const auto revalidated_resume = blocked_resume.get();
    expect(!revalidated_resume.authorized &&
           revalidated_resume.code == "emergency_stop" &&
           blocking_resume_workflow.phase() == ClickPhase::paused,
           "The workflow did not revalidate emergency stop after external authorization.");

}

void test_recovery_accepts_unchanged_value_version() {
    const auto fixture = make_click_fixture();
    for (const bool loading_case : {false, true}) {
        const ClickMonotonicTime base_time =
            loading_case ? ClickMonotonicTime{30000} : ClickMonotonicTime{20000};
        const std::string request_id = loading_case ?
            "synthetic-loading-timeout" : "synthetic-unexpected-state";
        FakeClickClock clock(base_time);
        RecordingClickInput input;
        std::atomic_bool stop{false};
        FakeResumeAuthority authority;
        authority.expected_request_id = request_id;
        authority.expected_authorization_id = request_id + "-authorization";
        ClickWorkflow workflow(input, stop, clock, authority);
        expect(observe_current_state(
                   workflow, fixture.source, base_time, request_id + "-seed").code ==
                   "state_updated",
               "The recovery value-version fixture state was not accepted.");
        expect(workflow.click({
            request_id,
            fixture.window,
            "synthetic-state-a",
            7,
            "synthetic-transition-a",
            std::nullopt
        }).submitted,
               "The recovery value-version fixture click was not submitted.");

        auto processed_v9 = fixture.source;
        processed_v9.id = request_id + "-v9";
        processed_v9.version = 9;
        processed_v9.transitions.clear();
        const auto v9_result = observe_at(clock, workflow, {
            request_id,
            processed_v9,
            base_time + 1,
            loading_case
        });
        if (loading_case) {
            expect(v9_result.accepted && v9_result.waiting &&
                       v9_result.code == "bottom_loading" &&
                       workflow.phase() == ClickPhase::pending_confirmation,
                   "A non-source loading frame did not keep confirmation pending.");
            clock.set(base_time + kClickConfirmationTimeout100ns);
            expect(workflow.poll().timed_out,
                   "The loading-version fixture did not time out.");
        } else {
            expect(v9_result.accepted && v9_result.paused &&
                       v9_result.code == "unexpected_state",
                   "A processed v9 frame did not enter the unexpected-state pause.");
        }

        const auto recovery = workflow.resume(request_id + "-authorization");
        expect(recovery.authorized,
               "The recovery value-version fixture was not authorized for recovery.");
        const auto recovery_start = clock.now_100ns();
        const auto boundary = observe_at(clock, workflow, {
            recovery.recovery_request_id,
            processed_v9,
            recovery_start,
            false
        });
        expect(!boundary.accepted &&
                   boundary.code == "recovery_frame_not_after_start" &&
                   workflow.phase() == ClickPhase::recovering,
               "Recovery accepted a frame captured at the authorization boundary.");

        const auto recovered = observe_at(clock, workflow, {
            recovery.recovery_request_id,
            processed_v9,
            recovery_start + 2,
            false
        });
        expect(recovered.accepted &&
                   recovered.code == "recovered" &&
                   recovered.phase == ClickPhase::idle,
               "Recovery did not accept an unchanged value version from a fresh frame.");
    }
}

void test_recovery_request_ids_cannot_reuse_closed_observations() {
    const auto fixture = make_click_fixture();
    const ClickRequestId historical_id{"review-probe#operator-recovery-1"};
    FakeClickClock clock(40000);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    FakeResumeAuthority authority;
    authority.expected_request_id = "review-probe";
    authority.expected_authorization_id = "review-probe-recovery";
    ClickWorkflow workflow(input, stop, clock, authority);

    const auto historical = observe_current_state(
        workflow, fixture.source, 40000, historical_id.value());
    expect(historical.accepted && historical.code == "state_updated",
           "The historical current-state observation was not settled.");
    expect(workflow.click({
        "review-probe",
        fixture.window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    }).submitted,
           "The review-probe click was not submitted.");
    clock.set(40000 + kClickConfirmationTimeout100ns);
    expect(workflow.poll().timed_out,
           "The review-probe click did not time out.");
    const auto recovery = workflow.resume("review-probe-recovery");
    expect(recovery.authorized && !recovery.recovery_request_id.empty(),
           "The review-probe timeout was not authorized for recovery.");
    expect(recovery.recovery_request_id != historical_id,
           "Recovery allocated a request ID already used by a settled observation.");
    const auto recovery_start = clock.now_100ns();

    auto fresh_state = fixture.source;
    fresh_state.version = 8;
    const auto historical_replay = observe_at(clock, workflow, {
        historical_id,
        fresh_state,
        recovery_start + 1,
        false
    });
    expect(!historical_replay.accepted &&
               historical_replay.code == "recovery_request_mismatch" &&
               workflow.phase() == ClickPhase::recovering,
           "A historical observation ID re-entered through the recovery path.");

    const auto recovered = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        fresh_state,
        recovery_start + 2,
        false
    });
    expect(recovered.accepted &&
               recovered.code == "recovered" &&
               recovered.phase == ClickPhase::idle,
           "The unique generated recovery ID could not settle a fresh frame.");
}

void test_click_submission_uses_reinspected_window_identity() {
    const auto fixture = make_click_fixture();
    auto limited_state = fixture.source;
    limited_state.window.identity_verified = false;
    limited_state.window.process_created = 0;
    limited_state.window.executable.clear();
    const auto inspected_window = fixture.window;

    FakeClickClock clock(50000);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    FakeResumeAuthority authority;
    authority.expected_request_id = "synthetic-inspected-identity";
    authority.expected_authorization_id = "operator-inspected-identity";
    ClickWorkflow workflow(input, stop, clock, authority);
    const auto limited_window = limited_state.window;
    input.inspector = [limited_window](const Window&) {
        return limited_window;
    };

    expect(observe_current_state(
               workflow, limited_state, 50000, "inspected-identity-seed").accepted,
           "The limited-identity fixture state was not accepted.");
    const auto weak_identity = workflow.click({
        "synthetic-inspected-weak-identity",
        limited_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(!weak_identity.admitted &&
               weak_identity.code == "window_identity_unverified" &&
               weak_identity.phase == ClickPhase::idle &&
               input.calls.empty() &&
               workflow.status().input_enabled,
           "Weak process identity passed both observation and reinspection gates.");

    input.inspector = [inspected_window](const Window&) {
        return inspected_window;
    };

    const auto submitted = workflow.click({
        "synthetic-inspected-identity",
        limited_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(submitted.submitted && input.calls.size() == 2 &&
               input.reused_submission_pair,
           "The reinspected-identity click did not use one submission for down/up.");
    expect(input.calls.at(0).submission.window.identity_verified &&
               input.calls.at(1).submission.window.identity_verified &&
               input.calls.at(0).submission.window.process_created ==
                   inspected_window.process_created &&
               input.calls.at(1).submission.window.process_created ==
                   inspected_window.process_created &&
               input.calls.at(0).submission.window.executable ==
                   inspected_window.executable &&
               input.calls.at(1).submission.window.executable ==
                   inspected_window.executable,
           "Down/up discarded the verified process identity from reinspection.");

    auto replaced_pending = limited_state;
    replaced_pending.id = "synthetic-replaced-pending";
    replaced_pending.version = 8;
    replaced_pending.window = inspected_window;
    ++replaced_pending.window.process_created;
    const auto rejected_pending = observe_at(clock, workflow, {
        "synthetic-inspected-identity",
        replaced_pending,
        50001,
        false
    });
    expect(!rejected_pending.accepted && rejected_pending.waiting &&
               rejected_pending.code == "observation_window_mismatch" &&
               workflow.phase() == ClickPhase::pending_confirmation,
           "Pending confirmation did not preserve the verified reinspected target.");

    auto unexpected = limited_state;
    unexpected.id = "synthetic-inspected-unexpected";
    unexpected.version = 9;
    unexpected.window = inspected_window;
    unexpected.transitions.clear();
    const auto unexpected_result = observe_at(clock, workflow, {
        "synthetic-inspected-identity",
        unexpected,
        50002,
        false
    });
    expect(unexpected_result.accepted &&
               unexpected_result.paused &&
               unexpected_result.code == "unexpected_state",
           "The inspected-identity fixture did not enter unexpected-state recovery.");
    const auto recovery = workflow.resume("operator-inspected-identity");
    expect(recovery.authorized,
           "The inspected-identity fixture was not authorized for recovery.");
    const auto recovery_start = clock.now_100ns();

    auto replaced_recovery = unexpected;
    replaced_recovery.id = "synthetic-replaced-recovery";
    replaced_recovery.version = 10;
    replaced_recovery.window = inspected_window;
    ++replaced_recovery.window.process_created;
    const auto rejected_recovery = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        replaced_recovery,
        recovery_start + 1,
        false
    });
    expect(!rejected_recovery.accepted &&
               rejected_recovery.code == "recovery_window_mismatch" &&
               workflow.phase() == ClickPhase::recovering,
           "Recovery did not preserve the verified reinspected target.");

    auto recovered_state = unexpected;
    recovered_state.id = "synthetic-inspected-recovered";
    recovered_state.version = 11;
    recovered_state.window = inspected_window;
    const auto recovered = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        recovered_state,
        recovery_start + 2,
        false
    });
    expect(recovered.accepted &&
               recovered.code == "recovered" &&
               workflow.status().input_enabled,
           "A matching verified target could not complete inspected-identity recovery.");
}

void test_click_bookkeeping_failure_and_recovery() {
    auto fixture = make_click_fixture();
    fixture.source.window.identity_verified = false;
    fixture.source.window.process_created = 0;
    fixture.source.window.executable.clear();
    FakeClickClock clock(100);
    RecordingClickInput input;
    input.inspector = [&](const Window&) { return fixture.window; };
    std::atomic_bool stop{false};
    FakeResumeAuthority authority;
    authority.expected_request_id = "clock-failure";
    authority.expected_authorization_id = "first-authorization";
    ClickWorkflow workflow(input, stop, clock, authority);
    expect(observe_current_state(workflow, fixture.source, 100, "seed").accepted,
           "The bookkeeping failure fixture was not accepted.");

    const auto failed_request = synthetic_request_for(fixture.source.window, "clock-failure");
    clock.fail_after(1);
    const auto failed = workflow.click(failed_request);
    const auto paused = workflow.status();
    expect(failed.code == "click_bookkeeping_failed" && failed.admitted && failed.submitted &&
               failed.event.admitted && failed.event.submitted &&
               failed.event.outcome == failed.code && failed.event.submitted_at_100ns == 0 &&
               failed.phase == ClickPhase::paused && paused.phase == ClickPhase::paused &&
               paused.pause_reason == ClickPauseReason::input_interrupted &&
               paused.paused_request_id == failed_request.request_id &&
               !paused.input_enabled && !paused.confirmation_deadline_100ns,
           "A post-release clock failure did not settle as a submitted, interrupted click.");
    expect(workflow.click(synthetic_request_for(fixture.source.window, "while-paused")).code ==
               "workflow_paused" && input.calls.size() == 2 && input.reused_submission_pair,
           "A post-release clock failure left the execution claim busy or sent more input.");

    stop = true;
    expect(workflow.resume("first-authorization").code == "emergency_stop" && authority.calls == 0,
           "Emergency stop did not block recovery authorization.");
    stop = false;
    clock.fail_after(0);
    bool resume_threw = false;
    try {
        (void)workflow.resume("first-authorization");
    } catch (int) {
        resume_threw = true;
    }
    expect(resume_threw && workflow.phase() == ClickPhase::paused && authority.calls == 1,
           "A resume clock failure did not preserve the recoverable pause.");

    authority.expected_authorization_id = "second-authorization";
    const auto recovery = workflow.resume("second-authorization");
    expect(recovery.authorized && recovery.phase == ClickPhase::recovering &&
               authority.calls == 2 && recovery.recovery_request_id != failed_request.request_id,
           "The click could not be reauthorized after a resume clock failure.");
    clock.set(101);
    auto recovered_state = fixture.source;
    recovered_state.window = fixture.window;
    auto replaced_state = recovered_state;
    ++replaced_state.window.process_created;
    const auto replaced = workflow.observe(
        {recovery.recovery_request_id, replaced_state, 101, false});
    expect(!replaced.accepted && replaced.code == "recovery_window_mismatch" &&
               workflow.phase() == ClickPhase::recovering,
           "A replacement process passed recovery using a weak window identity.");

    const ClickObservation fresh{recovery.recovery_request_id, recovered_state, 101, false};
    clock.fail_after(0);
    bool observe_threw = false;
    try {
        (void)workflow.observe(fresh);
    } catch (int) {
        observe_threw = true;
    }
    expect(observe_threw && workflow.phase() == ClickPhase::recovering &&
               workflow.status().observation_request_id == recovery.recovery_request_id,
           "A recovery observation clock failure discarded the recovery claim.");
    expect(workflow.observe(fresh).code == "recovered" && workflow.status().input_enabled &&
               input.calls.size() == 2,
           "A fresh frame from the original process did not recover without resending input.");
    expect(workflow.click(failed_request).code == "request_id_invalid" &&
               workflow.click(synthetic_request_for(fixture.window, "after-recovery")).code ==
                   "ok" && input.calls.size() == 4,
           "Recovery did not close the original request and permit a new click.");

    ClickWorkflow no_authority(input, stop, clock);
    expect(observe_current_state(no_authority, recovered_state, 101, "seed").accepted,
           "The bookkeeping fixture without an authority was not accepted.");
    clock.fail_after(1);
    expect(no_authority.click(synthetic_request_for(fixture.window, "no-authority")).code ==
               "click_bookkeeping_failed" &&
               no_authority.resume("operator").code == "operator_authorization_unavailable" &&
               no_authority.phase() == ClickPhase::paused,
           "The interrupted click could be recovered without an operator authority.");
}

void test_pending_rejects_empty_state_id_until_complete_frame() {
    const auto fixture = make_click_fixture();
    for (const bool has_empty_network_edge : {false, true}) {
        const ClickMonotonicTime base_time =
            has_empty_network_edge ? ClickMonotonicTime{71000} :
                                     ClickMonotonicTime{70000};
        const ClickRequestId request_id = has_empty_network_edge ?
            "synthetic-empty-pending-network" : "synthetic-empty-pending";
        FakeClickClock clock(base_time);
        RecordingClickInput input;
        std::atomic_bool stop{false};
        ClickWorkflow workflow(input, stop, clock);

        auto source_state = fixture.source;
        if (has_empty_network_edge) {
            source_state.network_outcomes = {
                {fixture.source.id, ClickStateId{}}
            };
        }
        expect(observe_current_state(
                   workflow, source_state, base_time, request_id.value() + "-seed").accepted,
               "The empty pending-state fixture was not accepted.");
        expect(workflow.click({
            request_id,
            fixture.window,
            "synthetic-state-a",
            source_state.version,
            "synthetic-transition-a",
            std::nullopt
        }).submitted,
               "The empty pending-state fixture click was not submitted.");

        auto empty_loading = source_state;
        empty_loading.id = "";
        empty_loading.version = 8;
        empty_loading.transitions.clear();
        const auto loading = observe_at(clock, workflow, {
            request_id,
            empty_loading,
            base_time + 1,
            true
        });
        expect(loading.accepted && loading.waiting &&
                   loading.code == "bottom_loading" &&
                   workflow.phase() == ClickPhase::pending_confirmation,
               "An ordinary empty-ID bottom-loading frame stopped pending confirmation.");

        auto empty_nonloading = empty_loading;
        empty_nonloading.version = 10;
        empty_nonloading.network_outcomes.clear();
        const auto rejected_empty = observe_at(clock, workflow, {
            request_id,
            empty_nonloading,
            base_time + 2,
            false
        });
        const auto pending_status = workflow.status();
        expect(!rejected_empty.accepted &&
                   rejected_empty.waiting &&
                   rejected_empty.code == "observation_state_invalid" &&
                   pending_status.phase == ClickPhase::pending_confirmation &&
                   pending_status.observation_request_id == request_id &&
                   pending_status.next_observation_at_100ns ==
                       base_time + 1 + kClickObservationInterval100ns &&
                   pending_status.should_stop_automatic_decisions &&
                   !pending_status.input_enabled,
               "An empty-ID non-loading frame advanced or settled pending confirmation.");

        auto complete_state = fixture.target;
        complete_state.version = 9;
        const auto confirmed = observe_at(clock, workflow, {
            request_id,
            complete_state,
            base_time + 2,
            false
        });
        expect(confirmed.accepted && confirmed.settled &&
                   confirmed.code == "confirmed" &&
                   confirmed.event.observed_state_version == 9,
               "A rejected empty-ID frame advanced the pending capture or version watermark.");
    }
}

void test_recovery_rejects_empty_state_id_until_complete_frame() {
    const auto fixture = make_click_fixture();
    FakeClickClock clock(60000);
    RecordingClickInput input;
    std::atomic_bool stop{false};
    FakeResumeAuthority authority;
    authority.expected_request_id = "synthetic-empty-state-id";
    authority.expected_authorization_id = "operator-empty-state-id";
    ClickWorkflow workflow(input, stop, clock, authority);

    expect(observe_current_state(
               workflow, fixture.source, 60000, "empty-state-id-seed").accepted,
           "The empty-state-ID fixture state was not accepted.");
    expect(workflow.click({
        "synthetic-empty-state-id",
        fixture.window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    }).submitted,
           "The empty-state-ID fixture click was not submitted.");
    clock.set(60000 + kClickConfirmationTimeout100ns);
    expect(workflow.poll().timed_out,
           "The empty-state-ID fixture did not time out.");
    const auto recovery = workflow.resume("operator-empty-state-id");
    expect(recovery.authorized,
           "The empty-state-ID fixture was not authorized for recovery.");
    const auto recovery_start = clock.now_100ns();

    auto empty_loading = fixture.source;
    empty_loading.id = "";
    empty_loading.version = 8;
    empty_loading.transitions.clear();
    const auto loading = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        empty_loading,
        recovery_start + 1,
        true
    });
    expect(loading.accepted && loading.waiting &&
               loading.code == "recovery_loading" &&
               workflow.phase() == ClickPhase::recovering,
           "An empty-ID bottom-loading frame no longer waited for a complete frame.");

    empty_loading.version = 9;
    const auto rejected_empty = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        empty_loading,
        recovery_start + 2,
        false
    });
    const auto recovering_status = workflow.status();
    expect(!rejected_empty.accepted &&
               workflow.phase() == ClickPhase::recovering &&
               recovering_status.should_stop_automatic_decisions &&
               !recovering_status.input_enabled,
           "A fresh recovery frame with an empty state ID unlocked decisions and input.");

    auto complete_state = fixture.source;
    complete_state.version = 9;
    const auto recovered = observe_at(clock, workflow, {
        recovery.recovery_request_id,
        complete_state,
        recovery_start + 3,
        false
    });
    expect(recovered.accepted &&
               recovered.code == "recovered" &&
               recovered.phase == ClickPhase::idle &&
               workflow.status().input_enabled,
           "A rejected empty-ID v9 frame advanced the recovery version watermark.");
}

void test_confirmation_and_network_outcomes() {
    const auto fixture = make_click_fixture();
    const auto& click_window = fixture.window;
    const auto synthetic_state = fixture.source;
    auto synthetic_target_state = fixture.target;
    FakeClickClock confirmation_clock(5000);
    RecordingClickInput confirmation_input;
    std::atomic_bool confirmation_stop{false};
    ClickWorkflow confirmation_workflow(confirmation_input, confirmation_stop, confirmation_clock);
    expect(observe_current_state(
               confirmation_workflow, synthetic_state, 5000, "confirmation-seed").code ==
               "state_updated",
           "The confirmed state was not accepted.");
    confirmation_clock.set(7200);
    const auto submitted = confirmation_workflow.click({
        "synthetic-confirm-a",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(submitted.admitted && submitted.submitted &&
           submitted.phase == ClickPhase::pending_confirmation,
           "Successful submission did not atomically enter pending confirmation.");
    expect(submitted.event.request_id == "synthetic-confirm-a" &&
           submitted.event.source_state_id == "synthetic-state-a" &&
           submitted.event.source_state_version == 7 &&
           submitted.event.transition_id == "synthetic-transition-a" &&
           submitted.event.expected_state_id == "synthetic-state-b" &&
           submitted.event.submitted_at_100ns == 7200,
           "The submission event did not retain its correlation and timing fields.");
    const auto overlapping = confirmation_workflow.click({
        "synthetic-confirm-b",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(!overlapping.admitted && !overlapping.submitted &&
           overlapping.code == "confirmation_pending" &&
           overlapping.phase == ClickPhase::pending_confirmation &&
           confirmation_input.calls.size() == 2,
           "A click was not rejected while confirmation was pending.");
    const auto not_after_submission = confirmation_workflow.observe({
        "synthetic-confirm-a",
        synthetic_target_state,
        7200,
        false
    });
    expect(!not_after_submission.accepted && not_after_submission.waiting &&
           !not_after_submission.settled &&
           not_after_submission.code == "observation_not_after_submission" &&
           not_after_submission.phase == ClickPhase::pending_confirmation &&
           confirmation_input.calls.size() == 2,
           "An observation at the submission timestamp advanced the pending operation.");
    const auto mismatched_observation = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-other",
        synthetic_target_state,
        7201,
        false
    });
    expect(!mismatched_observation.accepted && mismatched_observation.waiting &&
           mismatched_observation.code == "observation_request_mismatch" &&
           confirmation_workflow.phase() == ClickPhase::pending_confirmation,
           "An observation for another request advanced the pending operation.");
    const auto unavailable_time = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        synthetic_target_state,
        0,
        false
    });
    expect(!unavailable_time.accepted && unavailable_time.waiting &&
           unavailable_time.code == "observation_time_unavailable" &&
           confirmation_workflow.phase() == ClickPhase::pending_confirmation,
           "An observation without a capture timestamp advanced the pending operation.");
    auto future_capture_state = synthetic_target_state;
    future_capture_state.version = 8;
    const auto future_capture = confirmation_workflow.observe({
        "synthetic-confirm-a",
        future_capture_state,
        7202,
        false
    });
    expect(!future_capture.accepted && future_capture.waiting &&
           future_capture.code == "observation_time_in_future" &&
           confirmation_workflow.phase() == ClickPhase::pending_confirmation,
           "A pending observation captured after the workflow clock was accepted.");
    auto non_game_pending_state = synthetic_state;
    non_game_pending_state.window.title = "Other game";
    non_game_pending_state.version = 8;
    const auto non_game_pending = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        non_game_pending_state,
        7203,
        false
    });
    expect(!non_game_pending.accepted && non_game_pending.waiting &&
           non_game_pending.code == "window_mismatch" &&
           confirmation_workflow.phase() == ClickPhase::pending_confirmation,
           "A pending observation from a same-source non-game window was accepted.");
    auto hidden_pending_state = synthetic_state;
    hidden_pending_state.version = 9;
    hidden_pending_state.window.visible = false;
    const auto hidden_pending = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        hidden_pending_state,
        7204,
        false
    });
    expect(!hidden_pending.accepted && hidden_pending.waiting &&
           hidden_pending.code == "window_not_visible" &&
           confirmation_workflow.phase() == ClickPhase::pending_confirmation,
           "A pending observation from an unusable window was accepted.");
    auto loading_state = synthetic_state;
    loading_state.version = 10;
    const auto loading = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        loading_state,
        7205,
        true
    });
    expect(loading.accepted && loading.waiting && !loading.settled &&
           loading.code == "bottom_loading" &&
           loading.phase == ClickPhase::pending_confirmation,
           "Bottom loading did not keep confirmation pending.");
    auto repeated_source_state = synthetic_state;
    repeated_source_state.version = 11;
    const auto repeated_source = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        repeated_source_state,
        7206,
        false
    });
    expect(repeated_source.accepted && repeated_source.waiting && !repeated_source.settled &&
           repeated_source.code == "source_state",
           "The original state did not keep confirmation pending.");
    auto final_target_state = synthetic_target_state;
    final_target_state.version = 12;
    const auto final_confirmation = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        final_target_state,
        7207,
        false
    });
    expect(final_confirmation.accepted && final_confirmation.settled &&
           !final_confirmation.waiting && final_confirmation.code == "confirmed" &&
           final_confirmation.phase == ClickPhase::idle &&
           final_confirmation.event.request_id == submitted.event.request_id &&
           final_confirmation.event.source_state_version == 7 &&
           final_confirmation.event.expected_state_id == "synthetic-state-b" &&
           final_confirmation.event.observed_state_version == 12 &&
           final_confirmation.event.submitted_at_100ns == 7200 &&
           final_confirmation.event.observed_at_100ns == 7207,
           "The expected state did not complete the correlated confirmation event.");

    auto second_source_state = synthetic_state;
    second_source_state.version = 13;
    expect(observe_at(confirmation_clock, confirmation_workflow, {
               "post-confirm-source",
               second_source_state,
               7208,
               false
           }).code == "state_updated",
           "A later current-state observation did not reopen decision input.");
    const auto second_submission = confirmation_workflow.click({
        "synthetic-confirm-second",
        click_window,
        "synthetic-state-a",
        13,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(second_submission.submitted,
           "A second click after the first correlated observation was not submitted.");
    auto second_target_state = synthetic_target_state;
    second_target_state.version = 14;
    expect(observe_at(confirmation_clock, confirmation_workflow, {
               "synthetic-confirm-second",
               second_target_state,
               7209,
               false
           }).code == "confirmed",
           "The second correlated observation did not settle.");
    auto replay_source_state = synthetic_state;
    replay_source_state.version = 15;
    const auto replay_first_closed_id = observe_at(confirmation_clock, confirmation_workflow, {
        "synthetic-confirm-a",
        replay_source_state,
        7210,
        false
    });
    expect(!replay_first_closed_id.accepted &&
           replay_first_closed_id.code == "no_pending_observation",
           "A correlated observation ID re-entered idle after a later closure.");

    auto network_source_state = synthetic_state;
    network_source_state.network_outcomes = {
        {"synthetic-state-a", "synthetic-network-outcome"}
    };
    auto network_outcome_state = network_source_state;
    network_outcome_state.id = "synthetic-network-outcome";
    network_outcome_state.version = 8;
    network_outcome_state.transitions.clear();
    network_outcome_state.network_outcomes.clear();
    FakeClickClock network_clock(8000);
    RecordingClickInput network_input;
    std::atomic_bool network_stop{false};
    ClickWorkflow network_workflow(network_input, network_stop, network_clock);
    expect(observe_current_state(
               network_workflow, network_source_state, 8000, "network-seed").code == "state_updated",
           "The network-outcome source state was not accepted.");
    const auto network_submission = network_workflow.click({
        "synthetic-network-request",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(network_submission.submitted &&
           network_submission.phase == ClickPhase::pending_confirmation,
           "The network-outcome click did not enter pending confirmation.");
    const auto pending_bypass = observe_current_state(
        network_workflow, network_outcome_state, 8000, "pending-state-bypass");
    expect(!pending_bypass.accepted &&
           pending_bypass.code == "observation_request_mismatch" &&
           pending_bypass.phase == ClickPhase::pending_confirmation,
           "A current-state observation bypassed pending confirmation.");
    const auto network_result = observe_at(network_clock, network_workflow, {
        "synthetic-network-request",
        network_outcome_state,
        8001,
        false
    });
    expect(network_result.accepted && network_result.settled &&
           !network_result.waiting && !network_result.paused &&
           network_result.code == "network_outcome" &&
           network_result.phase == ClickPhase::idle &&
           network_result.event.expected_state_id == "synthetic-state-b" &&
           network_result.event.observed_state_id == "synthetic-network-outcome",
           "An exact trusted network edge did not end confirmation as a network outcome.");

    auto unrelated_network_source = synthetic_state;
    unrelated_network_source.network_outcomes = {
        {"synthetic-other-source", "synthetic-network-outcome"}
    };
    FakeClickClock unexpected_clock(8500);
    RecordingClickInput unexpected_input;
    std::atomic_bool unexpected_stop{false};
    FakeResumeAuthority unexpected_authority;
    unexpected_authority.expected_request_id = "synthetic-unexpected-request";
    unexpected_authority.expected_authorization_id = "operator-unexpected-token";
    ClickWorkflow unexpected_workflow(
        unexpected_input, unexpected_stop, unexpected_clock, unexpected_authority);
    expect(observe_current_state(
               unexpected_workflow, unrelated_network_source, 8500, "unexpected-seed").code ==
               "state_updated",
           "The unrelated network source state was not accepted.");
    unexpected_workflow.click({
        "synthetic-unexpected-request",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    const auto unexpected_result = observe_at(unexpected_clock, unexpected_workflow, {
        "synthetic-unexpected-request",
        network_outcome_state,
        8501,
        false
    });
    expect(unexpected_result.accepted && unexpected_result.settled &&
           unexpected_result.paused && unexpected_result.code == "unexpected_state" &&
           unexpected_result.phase == ClickPhase::paused,
           "A state without the exact trusted network edge was not treated as unexpected.");
    unexpected_clock.set(8502);
    expect(!observe_current_state(
                unexpected_workflow, synthetic_state, 8502, "paused-state-bypass").accepted,
           "A current-state observation bypassed the unexpected-state pause.");
    const auto paused_click = unexpected_workflow.click({
        "synthetic-paused-request",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(!paused_click.admitted && paused_click.code == "workflow_paused" &&
           unexpected_input.calls.size() == 2,
           "A paused workflow accepted another click.");
    const auto paused_observation = observe_at(unexpected_clock, unexpected_workflow, {
        "synthetic-unexpected-request",
        network_outcome_state,
        8502,
        false
    });
    expect(!paused_observation.accepted && paused_observation.paused &&
           paused_observation.code == "workflow_paused",
           "A late observation advanced a paused workflow.");
    unexpected_clock.set(8502);
    const auto unexpected_recovery =
        unexpected_workflow.resume("operator-unexpected-token");
    expect(unexpected_recovery.authorized &&
           unexpected_recovery.code == "recovery_observation_required" &&
           unexpected_recovery.request_id == "synthetic-unexpected-request" &&
           unexpected_recovery.phase == ClickPhase::recovering,
           "An unexpected-state pause did not enter operator-authorized recovery.");
    auto unexpected_recovered_state = synthetic_state;
    unexpected_recovered_state.version = 9;
    const auto recovered_from_unexpected =
        observe_at(unexpected_clock, unexpected_workflow, {
            unexpected_recovery.recovery_request_id,
            unexpected_recovered_state,
            8503,
            false
        });
    expect(recovered_from_unexpected.accepted &&
           recovered_from_unexpected.code == "recovered" &&
           recovered_from_unexpected.phase == ClickPhase::idle,
           "A fresh frame did not recover an unexpected-state pause.");

}

void test_stale_and_concurrent_observations() {
    const auto fixture = make_click_fixture();
    const auto& click_window = fixture.window;
    const auto synthetic_state = fixture.source;
    auto synthetic_target_state = fixture.target;
    FakeClickClock stale_clock(9000);
    RecordingClickInput stale_input;
    std::atomic_bool stale_stop{false};
    ClickWorkflow stale_workflow(stale_input, stale_stop, stale_clock);
    expect(observe_current_state(stale_workflow, synthetic_state, 9000, "stale-seed").code ==
               "state_updated",
           "The stale-observation fixture state was not accepted.");
    stale_workflow.click({
        "synthetic-stale-request",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    auto newer_source_state = synthetic_state;
    newer_source_state.version = 8;
    const auto newer_source = observe_at(stale_clock, stale_workflow, {
        "synthetic-stale-request",
        newer_source_state,
        9001,
        false
    });
    expect(newer_source.accepted && newer_source.waiting,
           "A newer source-state observation was not accepted.");
    auto stale_time_target = synthetic_target_state;
    stale_time_target.version = 9;
    const auto stale_time = observe_at(stale_clock, stale_workflow, {
        "synthetic-stale-request",
        stale_time_target,
        9001,
        false
    });
    expect(!stale_time.accepted && stale_time.waiting &&
           stale_time.code == "observation_stale_time",
           "An older capture time was not rejected.");
    auto unchanged_source_state = synthetic_state;
    unchanged_source_state.version = 8;
    const auto unchanged_version = observe_at(stale_clock, stale_workflow, {
        "synthetic-stale-request",
        unchanged_source_state,
        9002,
        false
    });
    expect(unchanged_version.accepted && unchanged_version.waiting &&
           unchanged_version.code == "source_state",
           "An unchanged value version from a newer frame was not accepted.");

    stale_clock.set(9010);
    std::atomic<int> observation_ready{0};
    std::atomic_bool release_observations{false};
    std::vector<std::future<ClickObservationResult>> observation_jobs;
    for (int i = 0; i < 8; ++i) {
        observation_jobs.push_back(std::async(std::launch::async, [&, i] {
            ++observation_ready;
            while (!release_observations.load()) std::this_thread::yield();
            auto target = synthetic_target_state;
            target.version = static_cast<std::uint64_t>(9 + i);
            return stale_workflow.observe({
                "synthetic-stale-request",
                target,
                static_cast<ClickMonotonicTime>(9003 + i),
                false
            });
        }));
    }
    const auto observation_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (observation_ready.load() != 8 &&
           std::chrono::steady_clock::now() < observation_deadline) {
        std::this_thread::yield();
    }
    expect(observation_ready.load() == 8, "Concurrent observations did not reach the seam.");
    release_observations = true;
    int confirmed_observations = 0;
    int closed_observations = 0;
    for (auto& job : observation_jobs) {
        const auto result = job.get();
        if (result.settled) {
            ++confirmed_observations;
            expect(result.code == "confirmed", "A concurrent observation did not confirm.");
        } else {
            ++closed_observations;
            expect(result.code == "no_pending_observation",
                   "A losing concurrent observation did not see a closed pending operation.");
        }
    }
    expect(confirmed_observations == 1 && closed_observations == 7 &&
           stale_workflow.phase() == ClickPhase::idle &&
           stale_input.calls.size() == 2,
           "Concurrent observations settled the pending operation more than once.");

}

void test_click_admission_and_validation() {
    const auto fixture = make_click_fixture();
    const auto& click_window = fixture.window;
    const auto synthetic_state = fixture.source;
    auto synthetic_target_state = fixture.target;
    RecordingClickInput click_input;
    std::atomic_bool emergency_stop{false};
    FakeClickClock click_clock(10000);
    ClickWorkflow click_workflow(click_input, emergency_stop, click_clock);
    const auto future_idle_observation = click_workflow.observe({
        "future-idle",
        synthetic_state,
        10001,
        false
    });
    expect(!future_idle_observation.accepted &&
           future_idle_observation.code == "observation_time_in_future",
           "An idle observation captured after the workflow clock was accepted.");
    expect(observe_current_state(click_workflow, synthetic_state, 10000, "click-seed").code ==
               "state_updated",
           "The click fixture state was not accepted.");
    const auto click_result = click_workflow.click({
        "synthetic-request-a",
        click_window,
        "synthetic-state-a",
        7,
        "synthetic-transition-a",
        std::nullopt
    });
    expect(click_result.admitted && click_result.submitted && click_result.code == "ok",
           "A valid synthetic transition was not submitted.");
    expect(click_result.point == ClientPoint{40, 20} &&
           click_result.event.point == ClientPoint{40, 20},
           "Default transition center was not retained in the result event.");
    expect(click_input.calls.size() == 2, "A valid click did not produce one down/up pair.");
    expect(click_input.calls[0].down && !click_input.calls[1].down,
           "Input calls were not ordered down then up.");
    expect(click_input.reused_submission_pair,
           "The input pair did not reuse one immutable submission value.");
    expect(click_input.calls[0].submission.window.hwnd == click_window.hwnd,
           "The input submission did not retain the admitted target.");
    expect(click_input.calls[0].submission.point == click_result.point &&
           click_input.calls[1].submission.point == click_result.point,
           "The input pair did not use the admitted point.");
    expect(click_input.calls[0].submission.request_id == "synthetic-request-a" &&
           click_input.calls[1].submission.request_id == "synthetic-request-a",
           "Input calls were not correlated with the request ID.");
    click_clock.set(10001);
    const auto confirmed = observe_at(click_clock, click_workflow, {
        "synthetic-request-a",
        synthetic_target_state,
        10001,
        false
    });
    expect(confirmed.accepted && confirmed.settled && !confirmed.waiting &&
           confirmed.code == "confirmed" && confirmed.phase == ClickPhase::idle,
           "The expected synthetic state did not complete confirmation.");
    expect(confirmed.event.request_id == click_result.event.request_id &&
           confirmed.event.source_state_version == click_result.event.source_state_version &&
           confirmed.event.expected_state_id == "synthetic-state-b" &&
           confirmed.event.observed_state_version == 8 &&
           confirmed.event.submitted_at_100ns == 10000 &&
           confirmed.event.observed_at_100ns == 10001,
           "The observation event did not retain submission correlation and timing.");
    auto restored_source_state = synthetic_state;
    restored_source_state.version = 9;
    click_clock.set(10002);
    expect(observe_current_state(
               click_workflow, restored_source_state, 10002, "click-source-restored").code ==
               "state_updated",
           "The original state could not be updated through observation.");

    const auto rejected_without_input = [&](const ClickRequest& request, const std::string& code) {
        const auto before = click_input.calls.size();
        const auto result = click_workflow.click(request);
        expect(!result.admitted && !result.submitted && result.code == code,
               "Synthetic invalid click was not rejected with its specific reason.");
        expect(click_input.calls.size() == before, "Rejected click reached the input sink.");
        return result;
    };
    auto synthetic_request = ClickRequest{
        "synthetic-request-b",
        click_window,
        "synthetic-state-a",
        9,
        "synthetic-transition-a",
        ClientPoint{25, 12}
    };
    click_clock.set(10002);
    const auto explicit_point = click_workflow.click(synthetic_request);
    expect(explicit_point.admitted && explicit_point.submitted &&
           explicit_point.point == ClientPoint{25, 12} && click_input.calls.size() == 4,
           "An explicit in-region client point was not accepted.");
    click_clock.set(10003);
    auto explicit_target_state = synthetic_target_state;
    explicit_target_state.version = 10;
    const auto explicit_confirmed = observe_at(click_clock, click_workflow, {
        "synthetic-request-b",
        explicit_target_state,
        10003,
        false
    });
    expect(explicit_confirmed.accepted && explicit_confirmed.settled &&
           explicit_confirmed.code == "confirmed",
           "The explicit-point submission did not reach the expected state.");
    auto final_source_state = synthetic_state;
    final_source_state.version = 11;
    click_clock.set(10004);
    expect(observe_current_state(
               click_workflow, final_source_state, 10004, "click-source-final").code ==
               "state_updated",
           "The original state could not be updated after the explicit-point submission.");
    synthetic_request.state_version = 11;
    auto request = synthetic_request; request.request_id = "synthetic-stale";
    request.state_version = 10;
    rejected_without_input(request, "state_stale");
    request = synthetic_request; request.request_id = "synthetic-client-x";
    request.client_point = ClientPoint{-1, 12};
    const auto outside_client = rejected_without_input(request, "coordinate_outside_client");
    expect(outside_client.point == ClientPoint{-1, 12} &&
           outside_client.event.point == ClientPoint{-1, 12} &&
           outside_client.event.expected_state_id == "synthetic-state-b",
           "A coordinate rejection lost the explicit point or parsed target.");
    request = synthetic_request; request.request_id = "synthetic-region";
    request.client_point = ClientPoint{19, 12};
    const auto outside_region = rejected_without_input(request, "coordinate_outside_transition");
    expect(outside_region.point == ClientPoint{19, 12} &&
           outside_region.event.point == ClientPoint{19, 12} &&
           outside_region.event.expected_state_id == "synthetic-state-b",
           "A transition-coordinate rejection lost known request facts.");
    request = synthetic_request; request.request_id = "synthetic-window";
    request.target.hwnd = 999;
    rejected_without_input(request, "window_mismatch");
    request = synthetic_request; request.request_id = "synthetic-client-range";
    request.target.width++;
    rejected_without_input(request, "window_mismatch");
    request = synthetic_request; request.request_id = "synthetic-client-origin";
    request.target.left++;
    rejected_without_input(request, "window_mismatch");
    request = synthetic_request; request.request_id = "synthetic-transition";
    request.transition_id = "synthetic-transition-missing";
    rejected_without_input(request, "transition_not_allowed");

    click_input.inspector = [](const Window& window) {
        auto moved = window;
        ++moved.left;
        return moved;
    };
    request = synthetic_request; request.request_id = "synthetic-probe-moved";
    const auto moved_before_input = click_workflow.click(request);
    expect(!moved_before_input.admitted && moved_before_input.code == "window_changed" &&
           click_input.calls.size() == 4,
           "A target moved after observation reached the input sink.");

    click_input.inspector = [](const Window&) -> Window {
        throw Error("window_changed", "Synthetic target closed during re-probe.");
    };
    request = synthetic_request; request.request_id = "synthetic-probe-closed";
    const auto closed_before_input = click_workflow.click(request);
    expect(!closed_before_input.admitted && closed_before_input.code == "window_changed" &&
           click_input.calls.size() == 4,
           "A target closed after observation reached the input sink.");

    click_input.inspector = [](const Window& window) {
        auto hidden = window;
        hidden.visible = false;
        return hidden;
    };
    request = synthetic_request; request.request_id = "synthetic-probe-hidden";
    const auto hidden_before_input = click_workflow.click(request);
    expect(!hidden_before_input.admitted &&
           hidden_before_input.code == "window_not_visible" &&
           click_input.calls.size() == 4,
           "An unusable re-probed target reached the input sink.");

    click_input.inspector = [](const Window& window) {
        auto limited = window;
        limited.identity_verified = false;
        return limited;
    };
    request = synthetic_request; request.request_id = "synthetic-probe-limited";
    const auto limited_before_input = click_workflow.click(request);
    expect(!limited_before_input.admitted &&
           limited_before_input.code == "window_changed" &&
           click_input.calls.size() == 4,
           "A re-probed window with downgraded process identity reached input.");

    click_input.inspector = [](const Window& window) {
        auto replaced = window;
        ++replaced.process_created;
        return replaced;
    };
    request = synthetic_request; request.request_id = "synthetic-probe-replaced";
    const auto replaced_before_input = click_workflow.click(request);
    expect(!replaced_before_input.admitted &&
           replaced_before_input.code == "window_changed" &&
           click_input.calls.size() == 4,
           "A replaced process identity reached input after re-probe.");

    click_input.inspector = [&](const Window& window) {
        emergency_stop = true;
        return window;
    };
    request = synthetic_request; request.request_id = "synthetic-probe-stop";
    const auto stopped_during_probe = click_workflow.click(request);
    expect(!stopped_during_probe.admitted &&
           !stopped_during_probe.event.admitted &&
           !stopped_during_probe.submitted &&
           stopped_during_probe.code == "emergency_stop" &&
           click_input.calls.size() == 4,
           "Emergency stop before completed admission was inconsistent or sent input.");
    emergency_stop = false;
    click_input.inspector = [](const Window& window) {
        return window;
    };

    auto unusable_state = synthetic_state;
    unusable_state.version = 12;
    unusable_state.window.visible = false;
    click_clock.set(10005);
    const auto unusable_observation = observe_current_state(
        click_workflow, unusable_state, 10005, "unusable-observation");
    expect(!unusable_observation.accepted &&
           unusable_observation.code == "window_not_visible",
           "An unusable window was installed as a confirmed state.");

    auto paid_state = synthetic_state;
    paid_state.version = 12;
    paid_state.transitions.push_back(
        {"synthetic-transition-paid", "synthetic-state-a", "synthetic-state-paid", {0, 0, 10, 10}, ClickAction::paid});
    paid_state.transitions.push_back(
        {"synthetic-transition-paid-overlap", "synthetic-state-a", "synthetic-state-paid", {35, 15, 45, 25},
         ClickAction::paid});
    paid_state.transitions.push_back(
        {"synthetic-transition-paid-overflow", "synthetic-state-a", "synthetic-state-paid",
         {-10, -5, 41, 31}, ClickAction::paid});
    expect(observe_current_state(
               click_workflow, paid_state, 10005, "paid-observation").code == "state_updated",
           "The paid-region fixture state was not accepted.");
    synthetic_request.state_version = 12;
    request = synthetic_request; request.request_id = "synthetic-paid";
    request.transition_id = "synthetic-transition-paid"; request.client_point = ClientPoint{5, 5};
    const auto paid_explicit = rejected_without_input(request, "paid_action_forbidden");
    expect(paid_explicit.point == ClientPoint{5, 5} &&
           paid_explicit.event.point == ClientPoint{5, 5} &&
           paid_explicit.event.expected_state_id == "synthetic-state-paid",
           "A paid-action rejection lost the explicit point or parsed target.");
    request = synthetic_request; request.request_id = "synthetic-paid-overlap-explicit";
    request.client_point = ClientPoint{40, 20};
    rejected_without_input(request, "paid_action_forbidden");
    request = synthetic_request; request.request_id = "synthetic-paid-overlap";
    request.client_point = std::nullopt;
    const auto paid_default = rejected_without_input(request, "paid_action_forbidden");
    expect(paid_default.point == ClientPoint{40, 20} &&
           paid_default.event.point == ClientPoint{40, 20} &&
           paid_default.event.expected_state_id == "synthetic-state-b",
           "A paid-region overflow bypassed the default transition point.");

    auto stopped_source_state = synthetic_state;
    stopped_source_state.version = 13;
    click_clock.set(10006);
    expect(observe_current_state(
               click_workflow, stopped_source_state, 10006, "stop-source-observation").code ==
               "state_updated",
           "The emergency-stop fixture source state was not accepted.");
    synthetic_request.state_version = 13;
    emergency_stop = true;
    request = synthetic_request; request.request_id = "synthetic-stopped";
    rejected_without_input(request, "emergency_stop");
    emergency_stop = false;

}

void test_overlapping_clicks_and_input_faults() {
    const auto fixture = make_click_fixture();
    const auto& click_window = fixture.window;
    const auto synthetic_state = fixture.source;
    auto synthetic_target_state = fixture.target;
    auto synthetic_request = synthetic_request_for(
        click_window, "synthetic-request-b", 7, ClientPoint{25, 12});
    auto request = synthetic_request;
    BlockingClickInput blocking_input;
    std::atomic_bool no_emergency_stop{false};
    FakeClickClock blocking_clock(20000);
    ClickWorkflow concurrent_click_workflow(blocking_input, no_emergency_stop, blocking_clock);
    expect(observe_current_state(
               concurrent_click_workflow, synthetic_state, 20000, "blocking-seed").code ==
               "state_updated",
           "The blocking fixture state was not accepted.");
    auto first_request = synthetic_request;
    first_request.request_id = "synthetic-concurrent-first";
    first_request.state_version = 7;
    auto overlapping_request = synthetic_request;
    overlapping_request.request_id = "synthetic-concurrent-second";
    overlapping_request.state_version = 7;
    auto first_click = std::async(std::launch::async, [&] {
        return concurrent_click_workflow.click(first_request);
    });
    const auto down_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!blocking_input.down_entered.load() && std::chrono::steady_clock::now() < down_deadline)
        std::this_thread::yield();
    expect(blocking_input.down_entered.load(), "The first synthetic click never reached press.");
    blocking_clock.set(20001);
    expect(observe_current_state(
               concurrent_click_workflow, synthetic_state, 20001, "executing-state-bypass").code ==
               "click_busy",
           "A current-state observation bypassed an in-progress input pair.");
    const auto observation_during_input = concurrent_click_workflow.observe({
        "synthetic-concurrent-first",
        synthetic_target_state,
        20001,
        false
    });
    expect(!observation_during_input.accepted &&
           observation_during_input.code == "click_busy" &&
           observation_during_input.phase == ClickPhase::executing,
           "An observation advanced a click before submission completed.");
    auto overlapping_click = std::async(std::launch::async, [&] {
        return concurrent_click_workflow.click(overlapping_request);
    });
    const bool rejected_during_input =
        overlapping_click.wait_for(std::chrono::milliseconds(500)) == std::future_status::ready;
    blocking_input.release_down = true;
    const auto first_result = first_click.get();
    const auto overlapping_result = overlapping_click.get();
    expect(first_result.submitted && first_result.code == "ok",
           "The admitted synthetic click did not finish after the sink unblocked.");
    blocking_clock.set(20002);
    const auto pending_state_bypass = observe_current_state(
        concurrent_click_workflow, synthetic_state, 20002, "pending-state-bypass");
    expect(!pending_state_bypass.accepted &&
           pending_state_bypass.code == "observation_request_mismatch" &&
           pending_state_bypass.phase == ClickPhase::pending_confirmation,
           "A current-state observation bypassed confirmation after input submission.");
    expect(rejected_during_input, "A concurrent click waited for the input sink mutex.");
    expect(!overlapping_result.admitted && overlapping_result.code == "click_busy",
           "An overlapping click was not rejected immediately.");
    expect(blocking_input.downs.load() == 1 && blocking_input.ups.load() == 1,
           "An overlapping click reached the input sink.");

    BlockingInspectionClickInput blocked_inspection_input;
    FakeClickClock blocked_inspection_clock(30000);
    ClickWorkflow blocked_inspection_workflow(
        blocked_inspection_input, no_emergency_stop, blocked_inspection_clock);
    expect(observe_current_state(
               blocked_inspection_workflow, synthetic_state, 30000, "inspection-seed").code ==
               "state_updated",
           "The blocked-inspection fixture state was not accepted.");
    request = synthetic_request; request.request_id = "synthetic-blocked-inspection";
    request.state_version = 7;
    auto blocked_inspection_click = std::async(std::launch::async, [&] {
        return blocked_inspection_workflow.click(request);
    });
    const auto inspection_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!blocked_inspection_input.inspect_entered.load() &&
           std::chrono::steady_clock::now() < inspection_deadline) {
        std::this_thread::yield();
    }
    expect(blocked_inspection_input.inspect_entered.load(),
           "The workflow did not invoke the injected target inspection.");
    auto responsive_status = std::async(std::launch::async, [&] {
        return blocked_inspection_workflow.status().phase;
    });
    const bool mutex_released =
        responsive_status.wait_for(std::chrono::milliseconds(500)) ==
        std::future_status::ready;
    blocked_inspection_input.release_inspection = true;
    const auto inspection_click = blocked_inspection_click.get();
    const auto inspection_phase = responsive_status.get();
    expect(mutex_released && inspection_phase == ClickPhase::executing &&
           inspection_click.submitted &&
           blocked_inspection_input.downs.load() == 1 &&
           blocked_inspection_input.ups.load() == 1,
           "Target inspection held the workflow mutex or bypassed input.");

    EmptyReleaseFailureClickInput release_failure_input;
    FakeResumeAuthority release_fault_authority;
    FakeClickClock release_failure_clock(21000);
    ClickWorkflow release_failure_workflow(
        release_failure_input, no_emergency_stop, release_failure_clock,
        release_fault_authority);
    expect(observe_current_state(
               release_failure_workflow, synthetic_state, 21000, "release-seed").code ==
               "state_updated",
           "The release-failure fixture state was not accepted.");
    request = synthetic_request; request.request_id = "synthetic-release-failure";
    request.state_version = 7;
    const auto release_failure = release_failure_workflow.click(request);
    expect(release_failure.admitted && !release_failure.submitted &&
           release_failure.code == "click_release_failed" && !release_failure.message.empty(),
           "A release failure without a diagnostic code was not reported as a release failure.");
    request.request_id = "synthetic-after-release-failure";
    const auto after_release_failure = release_failure_workflow.click(request);
    expect(!after_release_failure.admitted && after_release_failure.code == "click_faulted",
           "A release failure without a diagnostic code did not lock out later input.");
    expect(release_failure_input.downs.load() == 1 && release_failure_input.ups.load() == 1,
           "Input continued after a failed release.");
    const auto faulted_resume = release_failure_workflow.resume("operator-fault-token");
    const auto faulted_status = release_failure_workflow.status();
    expect(!faulted_resume.authorized &&
           faulted_resume.code == "click_faulted" &&
           faulted_status.pause_reason == ClickPauseReason::input_fault &&
           faulted_status.should_stop_observation &&
           !faulted_status.input_enabled &&
           release_fault_authority.calls == 0,
           "Explicit recovery cleared or bypassed the button-release fault latch.");

    std::atomic_bool stop_during_down{false};
    StopDuringDownClickInput stopping_input(stop_during_down);
    FakeClickClock stopping_clock(22000);
    ClickWorkflow stopping_workflow(stopping_input, stop_during_down, stopping_clock);
    expect(observe_current_state(
               stopping_workflow, synthetic_state, 22000, "stopping-seed").code == "state_updated",
           "The emergency-stop-during-input fixture state was not accepted.");
    request = synthetic_request; request.request_id = "synthetic-stop-during-down";
    request.state_version = 7;
    const auto stopped_click = stopping_workflow.click(request);
    expect(stopped_click.admitted && stopped_click.submitted &&
           stopped_click.code == "emergency_stop_during_click" &&
           stopped_click.event.outcome == stopped_click.code,
           "Emergency stop during press was not reported.");
    expect(stopping_input.downs.load() == 1 && stopping_input.ups.load() == 1,
           "Emergency stop during press did not release the matching button.");
    request.request_id = "synthetic-after-stop-during-down";
    const auto after_stopped_click = stopping_workflow.click(request);
    expect(!after_stopped_click.admitted && after_stopped_click.code == "emergency_stop" &&
           stopping_input.downs.load() == 1 && stopping_input.ups.load() == 1,
           "Emergency stop during press did not block later input.");

    PressFailureClickInput press_failure_input;
    FakeClickClock press_failure_clock(23000);
    ClickWorkflow press_failure_workflow(
        press_failure_input, no_emergency_stop, press_failure_clock);
    expect(observe_current_state(
               press_failure_workflow, synthetic_state, 23000, "press-seed").code ==
               "state_updated",
           "The press-failure fixture state was not accepted.");
    request = synthetic_request; request.request_id = "synthetic-press-failure";
    request.state_version = 7;
    const auto press_failure = press_failure_workflow.click(request);
    expect(press_failure.admitted && !press_failure.submitted &&
           press_failure.code == "click_press_failed" && press_failure_input.ups.load() == 0,
           "A failed press was not terminated without an unmatched release.");
    const auto after_press_failure = press_failure_workflow.click(request);
    expect(after_press_failure.admitted && after_press_failure.submitted &&
           after_press_failure.code == "ok" &&
           press_failure_input.downs.load() == 2 && press_failure_input.ups.load() == 1,
           "A failed press incorrectly retained the execution claim.");
}

} // namespace

void test_click_workflow() {
    test_click_rejects_unconfirmable_targets();
    test_early_rejection_event_facts();
    test_current_state_value_version_uses_capture_time();
    test_client_bounds_and_invalid_transition_region();
    test_recovery_requires_original_game_window();
    test_timeout_and_deadline();
    test_recovery_and_authorization();
    test_recovery_accepts_unchanged_value_version();
    test_recovery_request_ids_cannot_reuse_closed_observations();
    test_click_submission_uses_reinspected_window_identity();
    test_click_bookkeeping_failure_and_recovery();
    test_pending_rejects_empty_state_id_until_complete_frame();
    test_recovery_rejects_empty_state_id_until_complete_frame();
    test_confirmation_and_network_outcomes();
    test_stale_and_concurrent_observations();
    test_click_admission_and_validation();
    test_overlapping_clicks_and_input_faults();
}

} // namespace stronghold
