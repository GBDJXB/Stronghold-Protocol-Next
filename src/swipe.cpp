#include "stronghold/click.hpp"

#include <algorithm>

namespace stronghold {
namespace {

std::int32_t interpolate_axis(std::int32_t start, std::int32_t end,
                              ClickMonotonicTime elapsed, ClickMonotonicTime travel) {
    const auto duration = static_cast<std::int64_t>(travel);
    const auto delta = static_cast<std::int64_t>(end) - start;
    const auto numerator = delta * static_cast<std::int64_t>(elapsed);
    const auto bias = numerator < 0 ? -(duration / 2) : duration / 2;
    return static_cast<std::int32_t>(start + (numerator + bias) / duration);
}

bool intersects(const ClientRect& a, const ClientRect& b) {
    return std::max(a.left, b.left) < std::min(a.right, b.right) &&
           std::max(a.top, b.top) < std::min(a.bottom, b.bottom);
}

SwipeResult swipe_result(ClickEvent event, ClickPhase phase, std::string code,
                         std::string message) {
    event.outcome = code == "ok" ? "submitted" : code;
    return {event.request_id, event.admitted, event.submitted, std::move(code),
            std::move(message), phase, std::move(event)};
}

class SwipeRelease {
public:
    SwipeRelease(SwipeInput& input, const SwipeSubmission& submission,
                 std::optional<InputOutcome>& outcome) noexcept
        : input_(input), submission_(submission), outcome_(outcome) {}
    SwipeRelease(const SwipeRelease&) = delete;
    SwipeRelease& operator=(const SwipeRelease&) = delete;

    ~SwipeRelease() {
        if (!outcome_)
            outcome_ = input_.release(submission_).outcome;
    }

private:
    SwipeInput& input_;
    const SwipeSubmission& submission_;
    std::optional<InputOutcome>& outcome_;
};

} // namespace

std::vector<SwipeStep> plan_swipe(const SwipePath& path, ClickMonotonicTime step_100ns) {
    const auto count = (path.travel_100ns + step_100ns - 1) / step_100ns;
    std::vector<SwipeStep> plan;
    plan.reserve(static_cast<std::size_t>(count));
    for (ClickMonotonicTime i = 1; i <= count; ++i) {
        const auto elapsed = std::min(i * step_100ns, path.travel_100ns);
        const auto point = elapsed == path.travel_100ns
            ? path.end
            : ClientPoint{
                interpolate_axis(path.start.x, path.end.x, elapsed, path.travel_100ns),
                interpolate_axis(path.start.y, path.end.y, elapsed, path.travel_100ns),
            };
        plan.push_back({kSwipeHoldAfterPress100ns + elapsed, point});
    }
    return plan;
}

struct ClickWorkflow::SwipeExecution {
    enum class Completion {
        complete,
        stopped_while_held,
        interrupted,
        stopped_after_release,
        bookkeeping_failed,
    };

    SwipeTrace trace;
    Completion completion = Completion::complete;
    ClickMonotonicTime submitted_at_100ns = 0;

    void interrupt(std::string_view code, Completion reason = Completion::interrupted) noexcept {
        trace.interrupt_code = code;
        completion = reason;
    }
};

ClickWorkflow::ClickWorkflow(ClickInput& input, SwipeInput& swipe_input,
                             const std::atomic_bool& emergency_stop, ClickClock& clock,
                             ClickResumeAuthority& resume_authority)
    : input_(input),
      emergency_stop_(emergency_stop),
      clock_(clock),
      resume_authority_(&resume_authority),
      swipe_input_(&swipe_input) {}

SwipeResult ClickWorkflow::swipe(const SwipeRequest& request) {
    PendingClick pending;
    auto& event = pending.event;
    event.request_id = request.request_id;
    event.source_state_id = request.state_id;
    event.source_state_version = request.state_version;
    event.transition_id = request.transition_id;
    event.swipe.emplace().transition_id = request.transition_id;

    SwipeTransition transition;
    ClickMonotonicTime step_100ns = 0;
    std::vector<SwipeStep> plan;
    const auto reject = [&](std::string code, std::string message) {
        return swipe_result(std::move(event), phase_, std::move(code), std::move(message));
    };
    {
        std::lock_guard lock(mutex_);
        if (expire_pending_locked(clock_.now_100ns())) {
            auto result = reject("workflow_timed_out",
                "The previous input missed its observation deadline; the workflow is paused.");
            result.workflow_event = pause_event_;
            return result;
        }
        if (!swipe_input_)
            return reject("swipe_unavailable", "No swipe input adapter is attached.");
        if (const auto error = validate_input_request_locked(
                request.request_id, request.target, request.state_id, request.state_version))
            return reject(error->code, error->what());

        const auto& state = *state_;
        const auto match = find_transition(state, request.transition_id);
        if (match.conflict)
            return reject("transition_id_conflict",
                "The selected transition ID occurs more than once in the confirmed state.");
        if (match.click)
            return reject("transition_requires_click", "The selected transition requires a click.");
        if (!match.swipe)
            return reject("transition_not_allowed",
                "The selected transition is not allowed from the confirmed state.");

        const auto& selected = *match.swipe;
        if (selected.source_state != state.id)
            return reject("transition_state_mismatch",
                "The transition definition does not belong to the confirmed state.");
        const auto& path = selected.path;
        if (path.start == path.end || path.travel_100ns < kSwipeMinTravel100ns ||
            path.travel_100ns > kSwipeMaxTravel100ns)
            return reject("swipe_path_invalid", "The swipe must move within the allowed travel time.");

        step_100ns = swipe_input_->step_100ns();
        if (step_100ns < kSwipeMinStep100ns || step_100ns > kSwipeMaxStep100ns)
            return reject("swipe_step_invalid", "The swipe adapter step is outside the supported interval.");
        if (!valid_region(selected.safe_region, state.window))
            return reject("swipe_region_invalid", "The swipe region is empty or outside the client area.");
        if (!contains(selected.safe_region, path.start) || !contains(selected.safe_region, path.end))
            return reject("swipe_path_outside_region", "A swipe endpoint is outside the safe region.");
        if (std::any_of(state.transitions.begin(), state.transitions.end(),
                [&](const ClickTransition& candidate) {
                    return candidate.action == ClickAction::paid &&
                           candidate.source_state == state.id &&
                           intersects(selected.safe_region, candidate.allowed_region);
                }))
            return reject("paid_action_forbidden", "The swipe region overlaps a dangerous paid-action region.");

        if (const auto* enter = std::get_if<EnterState>(&selected.effect)) {
            if (enter->target_state.empty() || enter->target_state == state.id)
                return reject("swipe_effect_invalid", "The swipe must enter a different known state.");
            event.expected_state_id = enter->target_state;
        } else {
            const auto* shift = std::get_if<ShiftView>(&selected.effect);
            if (!shift || shift->from.empty() || shift->to.empty() || shift->from == shift->to)
                return reject("swipe_effect_invalid", "The swipe must shift between distinct known views.");
            if (!state.view_position || state.view_position->empty())
                return reject("view_position_unavailable", "The current view position is unknown.");
            if (*state.view_position != shift->from)
                return reject("view_position_mismatch", "The current view position differs from the swipe source.");
            event.expected_state_id = state.id;
        }

        plan = plan_swipe(path, step_100ns);
        transition = selected;
        pending.target = state.window;
        pending.network_outcomes = state.network_outcomes;
        pending.swipe_effect = selected.effect;
        event.swipe->planned_moves = plan.size();
        event.swipe->baseline_view = state.view_position;
        phase_ = ClickPhase::executing;
    }

    auto inspection = inspect_before_input(pending.target);
    if (const auto* error = std::get_if<Error>(&inspection)) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        return reject(error->code, error->what());
    }
    pending.target = std::get<Window>(std::move(inspection));
    const SwipeSubmission submission{
        pending.target, request.request_id, std::move(transition), step_100ns, request.press_by_100ns,
    };
    auto execution = execute_swipe(submission, plan, std::move(*event.swipe));

    std::lock_guard lock(mutex_);
    return settle_swipe_locked(std::move(pending), std::move(execution));
}

ClickWorkflow::SwipeExecution ClickWorkflow::execute_swipe(
    const SwipeSubmission& submission, const std::vector<SwipeStep>& plan, SwipeTrace trace) {
    using Completion = SwipeExecution::Completion;
    SwipeExecution execution{std::move(trace)};
    execution.trace.press = swipe_input_->press(submission).outcome;
    if (execution.trace.press == InputOutcome::not_applied)
        return execution;

    {
        const SwipeRelease release(*swipe_input_, submission, execution.trace.release);
        if (execution.trace.press == InputOutcome::applied) {
            try {
                execute_swipe_moves(submission, plan, execution);
            } catch (...) {
                execution.interrupt("clock_failed");
            }
        }
    }

    if (execution.trace.press == InputOutcome::applied &&
        execution.trace.release == InputOutcome::applied &&
        execution.completion == Completion::complete) {
        const bool stopped_after_release = emergency_stop_.load();
        try {
            execution.submitted_at_100ns = clock_.now_100ns();
        } catch (...) {
            execution.interrupt("clock_failed", Completion::bookkeeping_failed);
            return execution;
        }
        if (stopped_after_release || emergency_stop_.load())
            execution.completion = Completion::stopped_after_release;
    }
    return execution;
}

void ClickWorkflow::execute_swipe_moves(const SwipeSubmission& submission,
                                       const std::vector<SwipeStep>& plan, SwipeExecution& execution) {
    using Completion = SwipeExecution::Completion;
    const auto stop = [&] {
        execution.interrupt("emergency_stop", Completion::stopped_while_held);
    };
    const auto wait_until = [&](ClickMonotonicTime deadline) -> std::optional<ClickMonotonicTime> {
        for (;;) {
            const auto wait = swipe_input_->wait_until(deadline, emergency_stop_);
            if (emergency_stop_.load() || wait == SwipeWait::stopped) {
                stop();
                return std::nullopt;
            }
            if (wait == SwipeWait::failed) {
                execution.interrupt("wait_failed");
                return std::nullopt;
            }
            const auto now = clock_.now_100ns();
            if (now >= deadline)
                return now;
        }
    };

    const auto pressed_at = clock_.now_100ns();
    if (!wait_until(saturating_add(pressed_at, kSwipeHoldAfterPress100ns)))
        return;

    for (std::size_t i = 0; i < plan.size();) {
        const auto deadline = saturating_add(pressed_at, plan[i].at_100ns);
        const auto now = wait_until(deadline);
        if (!now)
            return;
        if (*now - deadline > kSwipeLateBudget100ns) {
            execution.interrupt("late_step");
            return;
        }

        auto due = i;
        while (due + 1 < plan.size() &&
               saturating_add(pressed_at, plan[due + 1].at_100ns) <= *now)
            ++due;
        execution.trace.skipped_moves += due - i;
        if (emergency_stop_.load()) {
            stop();
            return;
        }
        const auto point = plan[due].point;
        const auto move = swipe_input_->move(submission, point);
        if (move.outcome != InputOutcome::applied) {
            const auto fallback = move.outcome == InputOutcome::not_applied
                ? "move_not_applied" : "move_unknown";
            execution.interrupt(move.code.empty() ? fallback : move.code);
            return;
        }
        ++execution.trace.applied_moves;
        execution.trace.last_applied_point = point;
        i = due + 1;
    }

    const auto end_hold = saturating_add(clock_.now_100ns(), kSwipeEndHold100ns);
    wait_until(end_hold);
}

SwipeResult ClickWorkflow::settle_swipe_locked(PendingClick pending, SwipeExecution execution) {
    using Completion = SwipeExecution::Completion;
    auto& event = pending.event;
    event.admitted = true;
    event.swipe = std::move(execution.trace);
    event.submitted_at_100ns = execution.submitted_at_100ns;

    ClickPauseReason reason = ClickPauseReason::none;
    std::string_view code;
    std::string_view message;
    const auto& trace = *event.swipe;
    if (trace.release && trace.release != InputOutcome::applied) {
        code = "swipe_release_failed";
        message = "The swipe release was not confirmed; further input is disabled.";
        reason = ClickPauseReason::input_fault;
    } else if (trace.press == InputOutcome::not_applied) {
        code = "swipe_press_failed";
        message = "The swipe press was not applied.";
    } else if (trace.press == InputOutcome::unknown) {
        code = "swipe_press_unknown";
        message = "Whether the swipe pressed is unknown; further input is disabled.";
        reason = ClickPauseReason::input_fault;
    } else {
        switch (execution.completion) {
        case Completion::stopped_while_held:
            code = "emergency_stop_during_swipe";
            message = "Emergency stop interrupted the swipe; the gesture was released.";
            reason = ClickPauseReason::input_interrupted;
            break;
        case Completion::interrupted:
            code = "swipe_interrupted";
            message = "The swipe was interrupted and released; operator recovery is required.";
            reason = ClickPauseReason::input_interrupted;
            break;
        case Completion::bookkeeping_failed:
            code = "swipe_bookkeeping_failed";
            message = "The swipe was submitted, but recording its submission time failed.";
            reason = ClickPauseReason::input_interrupted;
            event.submitted = true;
            break;
        case Completion::stopped_after_release:
            code = "emergency_stop_after_swipe";
            message = "Emergency stop became active after the swipe was released.";
            event.submitted = true;
            break;
        case Completion::complete:
            code = "ok";
            message = "The swipe was submitted; confirmation is pending.";
            event.submitted = true;
            break;
        }
    }

    auto result = swipe_result(std::move(event), phase_, std::string(code), std::string(message));
    if (reason != ClickPauseReason::none) {
        if (reason == ClickPauseReason::input_fault)
            faulted_ = true;
        pause_locked(reason, result.event, pending.target);
    } else {
        closed_observation_ids_.insert(result.request_id);
        if (result.submitted) {
            pending.event = result.event;
            pending.last_capture_time = result.event.submitted_at_100ns;
            pending.deadline_at_100ns = saturating_add(
                pending.last_capture_time, kClickConfirmationTimeout100ns);
            pause_event_.reset();
            paused_request_id_ = {};
            paused_click_.reset();
            pause_reason_ = ClickPauseReason::none;
            pending_ = std::move(pending);
            phase_ = ClickPhase::pending_confirmation;
        } else {
            phase_ = ClickPhase::idle;
        }
    }

    result.phase = phase_;
    return result;
}

} // namespace stronghold
