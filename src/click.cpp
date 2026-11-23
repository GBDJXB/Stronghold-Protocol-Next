#include "stronghold/click.hpp"

#include <algorithm>
#include <exception>
#include <limits>
#include <utility>

namespace stronghold {
namespace {
ClickEvent event_for(const ClickRequest& request) {
    ClickEvent event;
    event.request_id = request.request_id;
    event.source_state_id = request.state_id;
    event.source_state_version = request.state_version;
    event.transition_id = request.transition_id;
    event.point = request.client_point;
    return event;
}

ClickResult rejected(ClickEvent event, ClickPhase phase, std::string code,
                     std::string message) {
    const auto point = event.point.value_or(ClientPoint{});
    event.outcome = code;
    return {
        event.request_id,
        false,
        false,
        std::move(code),
        std::move(message),
        point,
        phase,
        std::move(event),
    };
}

const ClickTransition* find_transition(
    const ConfirmedClickState& state, const ClickTransitionId& id) {
    const auto match = std::find_if(state.transitions.begin(), state.transitions.end(),
        [&](const ClickTransition& transition) { return transition.id == id; });
    return match == state.transitions.end() ? nullptr : &*match;
}

bool valid_region(const ClientRect& region, const Window& window) {
    return region.left >= 0 && region.top >= 0 &&
           region.right <= window.width && region.bottom <= window.height &&
           region.left < region.right && region.top < region.bottom;
}

bool contains(const ClientRect& region, ClientPoint point) {
    return point.x >= region.left && point.x < region.right &&
           point.y >= region.top && point.y < region.bottom;
}

bool intersects_paid_region(const ConfirmedClickState& state, ClientPoint point) {
    return std::any_of(state.transitions.begin(), state.transitions.end(),
        [&](const ClickTransition& transition) {
            return transition.action == ClickAction::paid &&
                   transition.source_state == state.id &&
                   contains(transition.allowed_region, point);
        });
}

ClientPoint center(const ClientRect& region) {
    return {
        region.left + (region.right - region.left) / 2,
        region.top + (region.bottom - region.top) / 2,
    };
}

bool has_network_outcome(const std::vector<TrustedNetworkOutcome>& outcomes,
                         const ClickStateId& source_state,
                         const ClickStateId& observed_state) {
    return std::any_of(outcomes.begin(), outcomes.end(),
        [&](const TrustedNetworkOutcome& outcome) {
            return outcome.source_state == source_state &&
                   outcome.observed_state == observed_state;
        });
}

std::optional<Error> validate_observed_window(
    const Window* expected, const Window& observed,
    std::string mismatch_code, std::string mismatch_message) {
    if (expected && !same_source(*expected, observed)) {
        return Error(std::move(mismatch_code), std::move(mismatch_message));
    }
    if (!is_game_window(observed)) {
        return Error("window_mismatch",
                     "The observed state is not a trusted game window.");
    }
    try {
        require_usable(observed);
    } catch (const Error& error) {
        return error;
    }
    return std::nullopt;
}

ClickRequestId make_recovery_request_id(const ClickRequestId& request_id,
                                        std::uint64_t sequence) {
    return ClickRequestId(
        request_id.value() + "#operator-recovery-" + std::to_string(sequence));
}

ClickMonotonicTime saturating_add(ClickMonotonicTime lhs, ClickMonotonicTime rhs) {
    const auto maximum = std::numeric_limits<ClickMonotonicTime>::max();
    return rhs > maximum - lhs ? maximum : lhs + rhs;
}
} // namespace

ClickWorkflow::ClickWorkflow(ClickInput& input, const std::atomic_bool& emergency_stop,
                             ClickClock& clock)
    : input_(input), emergency_stop_(emergency_stop), clock_(clock) {}

ClickWorkflow::ClickWorkflow(ClickInput& input, const std::atomic_bool& emergency_stop,
                             ClickClock& clock, ClickResumeAuthority& resume_authority)
    : input_(input),
      emergency_stop_(emergency_stop),
      clock_(clock),
      resume_authority_(&resume_authority) {}

bool ClickWorkflow::expire_pending_locked(ClickMonotonicTime now) {
    if (!pending_ || now < pending_->deadline_at_100ns)
        return false;

    ClickEvent event = pending_->event;
    event.outcome = "observation_timeout";
    pause_pending_locked(ClickPauseReason::observation_timeout, event);
    return true;
}

void ClickWorkflow::pause_pending_locked(ClickPauseReason reason, const ClickEvent& event) {
    paused_request_id_ = event.request_id;
    paused_click_ = PausedClick{pending_->target, pending_->last_state_version};
    closed_observation_ids_.insert(event.request_id);
    pause_event_ = event;
    pending_.reset();
    phase_ = ClickPhase::paused;
    pause_reason_ = reason;
}

bool ClickWorkflow::recoverable_pause_locked(
    const ClickRequestId& expected_request_id) const {
    const bool recoverable_reason =
        pause_reason_ == ClickPauseReason::observation_timeout ||
        pause_reason_ == ClickPauseReason::unexpected_state;
    return phase_ == ClickPhase::paused && recoverable_reason && paused_click_ && pause_event_ &&
           pause_event_->request_id == expected_request_id;
}

ClickWorkflowStatus ClickWorkflow::status_locked() const {
    ClickWorkflowStatus result;
    result.phase = phase_;
    result.pause_reason = pause_reason_;
    result.should_stop_observation =
        phase_ == ClickPhase::executing || phase_ == ClickPhase::paused || faulted_ ||
        emergency_stop_.load();
    result.should_stop_automatic_decisions =
        phase_ != ClickPhase::idle || !state_ || emergency_stop_.load() || faulted_;
    result.input_enabled = phase_ == ClickPhase::idle && state_ &&
                          !emergency_stop_.load() && !faulted_;

    if (phase_ == ClickPhase::pending_confirmation && pending_) {
        result.observation_request_id = pending_->event.request_id;
        result.confirmation_deadline_100ns = pending_->deadline_at_100ns;
        result.next_observation_at_100ns =
            saturating_add(pending_->last_capture_time, kClickObservationInterval100ns);
    } else if (phase_ == ClickPhase::recovering && recovery_) {
        result.observation_request_id = recovery_->request_id;
        result.next_observation_at_100ns =
            saturating_add(recovery_->last_capture_time, kClickObservationInterval100ns);
    } else if (phase_ == ClickPhase::idle && last_observation_capture_100ns_ != 0) {
        result.next_observation_at_100ns =
            saturating_add(last_observation_capture_100ns_, kClickObservationInterval100ns);
    }

    if (phase_ == ClickPhase::paused && !paused_request_id_.empty())
        result.paused_request_id = paused_request_id_;
    return result;
}

ClickResult ClickWorkflow::click(const ClickRequest& request) {
    Window target;
    ClientPoint point;
    ClickEvent event = event_for(request);
    {
        std::lock_guard lock(mutex_);
        if (expire_pending_locked(clock_.now_100ns())) {
            ClickResult result = rejected(event, phase_, "workflow_timed_out",
                "The previous click missed its five-second observation deadline; "
                "the workflow is paused.");
            result.workflow_event = pause_event_;
            return result;
        }
        if (phase_ == ClickPhase::executing)
            return rejected(event, phase_, "click_busy",
                "Another click is executing; the overlapping request was rejected immediately.");
        if (faulted_)
            return rejected(event, phase_, "click_faulted",
                "A previous input pair failed to complete; input remains disabled.");
        if (emergency_stop_.load())
            return rejected(event, phase_, "emergency_stop",
                "Emergency stop blocks all click input.");
        if (request.request_id.empty())
            return rejected(event, phase_, "request_id_invalid",
                "A non-empty request ID is required.");
        if (closed_observation_ids_.contains(request.request_id))
            return rejected(event, phase_, "request_id_invalid",
                "The request ID was already used by a completed observation.");
        if (phase_ == ClickPhase::pending_confirmation)
            return rejected(event, phase_, "confirmation_pending",
                "A submitted click is waiting for a later frame to confirm its transition.");
        if (phase_ == ClickPhase::recovering)
            return rejected(event, phase_, "recovery_pending",
                "Operator recovery must observe a fresh confirmed state before any new click.");
        if (phase_ == ClickPhase::paused)
            return rejected(event, phase_, "workflow_paused",
                "The workflow is paused and requires its applicable recovery path.");
        if (!state_)
            return rejected(event, phase_, "state_unavailable",
                "No confirmed state is available.");

        const auto& state = *state_;
        if (!same_source(state.window, request.target) || !is_game_window(state.window))
            return rejected(event, phase_, "window_mismatch",
                "The request target does not match the confirmed game window.");
        try {
            require_usable(state.window);
        } catch (const Error& error) {
            return rejected(event, phase_, error.code, error.what());
        }
        if (request.state_id != state.id || request.state_version != state.version)
            return rejected(event, phase_, "state_stale",
                "The request was based on a superseded confirmed state.");

        const auto* transition = find_transition(state, request.transition_id);
        if (!transition) {
            return rejected(event, phase_, "transition_not_allowed",
                "The selected transition is not allowed from the confirmed state.");
        }
        event.expected_state_id = transition->target_state;
        event.point = request.client_point;
        if (transition->source_state != state.id)
            return rejected(event, phase_, "transition_state_mismatch",
                "The transition definition does not belong to the confirmed state.");
        if (!valid_region(transition->allowed_region, state.window))
            return rejected(event, phase_, "transition_region_invalid",
                "The transition region is empty or outside the current client area.");

        point = request.client_point.value_or(center(transition->allowed_region));
        event.point = point;
        if (transition->action != ClickAction::ordinary)
            return rejected(event, phase_, "paid_action_forbidden",
                "Dangerous paid actions cannot be executed.");
        if (point.x < 0 || point.y < 0 || point.x >= state.window.width || point.y >= state.window.height)
            return rejected(event, phase_, "coordinate_outside_client",
                "The requested point is outside the target client area.");
        if (intersects_paid_region(state, point))
            return rejected(event, phase_, "paid_action_forbidden",
                "The requested point overlaps a dangerous paid-action region.");
        if (!contains(transition->allowed_region, point))
            return rejected(event, phase_, "coordinate_outside_transition",
                "The requested point is outside the selected transition region.");

        target = state.window;
        phase_ = ClickPhase::executing;
    }

    if (emergency_stop_.load()) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.admitted = false;
        event.outcome = "emergency_stop";
        return {request.request_id, false, false, "emergency_stop",
            "Emergency stop became active before input was sent.", point, phase_, std::move(event)};
    }

    Window inspected;
    try {
        inspected = input_.inspect_target(target);
    } catch (const Error& error) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.outcome = error.code;
        return {request.request_id, false, false, error.code, error.what(), point, phase_,
                std::move(event)};
    } catch (const std::exception& error) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.outcome = "window_inspection_failed";
        return {request.request_id, false, false, "window_inspection_failed", error.what(),
                point, phase_, std::move(event)};
    } catch (...) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.outcome = "window_inspection_failed";
        return {request.request_id, false, false, "window_inspection_failed",
                "The injected target inspection threw a non-standard exception.", point, phase_,
                std::move(event)};
    }
    if (!same_source(target, inspected) || !is_game_window(inspected)) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.outcome = "window_changed";
        return {request.request_id, false, false, "window_changed",
                "The target identity or client geometry changed before input.", point, phase_,
                std::move(event)};
    }
    if (!inspected.identity_verified || inspected.pid == 0 ||
        inspected.process_created == 0 || inspected.executable.empty()) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        return rejected(std::move(event), phase_, "window_identity_unverified",
                        "Input requires a verified target process identity.");
    }
    try {
        require_usable(inspected);
    } catch (const Error& error) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.outcome = error.code;
        return {request.request_id, false, false, error.code, error.what(), point, phase_,
                std::move(event)};
    }
    if (emergency_stop_.load()) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.admitted = false;
        event.outcome = "emergency_stop";
        return {request.request_id, false, false, "emergency_stop",
                "Emergency stop became active during target inspection; input was not sent.",
                point, phase_, std::move(event)};
    }

    const ClickSubmission submission{std::move(inspected), point, request.request_id};
    try {
        input_.left_down(submission);
    } catch (const std::exception& error) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.admitted = true;
        event.outcome = "click_press_failed";
        return {request.request_id, true, false, "click_press_failed", error.what(), point,
                phase_, std::move(event)};
    } catch (...) {
        std::lock_guard lock(mutex_);
        phase_ = ClickPhase::idle;
        event.admitted = true;
        event.outcome = "click_press_failed";
        return {request.request_id, true, false, "click_press_failed",
                "The input sink failed before committing a left-button press.", point, phase_,
                std::move(event)};
    }

    const bool stopped_during_input = emergency_stop_.load();
    bool release_failed = false;
    std::string release_detail;
    try {
        input_.left_up(submission);
    } catch (const std::exception& error) {
        release_failed = true;
        release_detail = error.what();
    } catch (...) {
        release_failed = true;
        release_detail = "The input sink threw a non-standard exception.";
    }

    {
        std::lock_guard lock(mutex_);
        if (release_failed) {
            faulted_ = true;
            phase_ = ClickPhase::paused;
            pause_reason_ = ClickPauseReason::input_fault;
            paused_request_id_ = request.request_id;
            if (release_detail.empty())
                release_detail = "The input sink threw while releasing the left button.";
            event.admitted = true;
            event.outcome = "click_release_failed";
            return {request.request_id, true, false, "click_release_failed",
                "Left-button release failed; further input is disabled. " + release_detail, point,
                phase_, std::move(event)};
        }
        event.admitted = true;
        event.submitted = true;
        event.submitted_at_100ns = clock_.now_100ns();
        const auto deadline_at = saturating_add(
            event.submitted_at_100ns, kClickConfirmationTimeout100ns);
        event.outcome = (stopped_during_input || emergency_stop_.load())
            ? "emergency_stop_during_click"
            : "submitted";
        pause_event_.reset();
        paused_request_id_ = {};
        paused_click_.reset();
        pause_reason_ = ClickPauseReason::none;
        pending_ = PendingClick{
            event,
            state_ ? state_->network_outcomes : std::vector<TrustedNetworkOutcome>{},
            state_ ? state_->version : request.state_version,
            event.submitted_at_100ns,
            deadline_at,
            submission.window,
        };
        phase_ = ClickPhase::pending_confirmation;
        if (stopped_during_input || emergency_stop_.load()) {
            return {request.request_id, true, true, "emergency_stop_during_click",
                "Emergency stop became active during input; the left-button pair was released.",
                point, phase_, event};
        }
    }
    return {request.request_id, true, true, "ok",
        "One left-button down/up pair was submitted; confirmation is pending.", point,
        ClickPhase::pending_confirmation, std::move(event)};
}

ClickEvent ClickWorkflow::observation_event_locked(
    const ClickObservation& observation) const {
    ClickEvent event;
    if (phase_ == ClickPhase::pending_confirmation && pending_) {
        event = pending_->event;
    } else if (phase_ == ClickPhase::recovering && recovery_) {
        event.request_id = recovery_->request_id;
    } else {
        event.request_id = observation.request_id;
    }
    event.observed_state_id = observation.state.id;
    event.observed_state_version = observation.state.version;
    event.observed_at_100ns = observation.captured_at_100ns;
    return event;
}

ClickObservationResult ClickWorkflow::observe_recovering_locked(
    const ClickObservation& observation) {
    if (emergency_stop_.load()) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "emergency_stop",
            "Emergency stop blocks a fresh recovery frame from unlocking the workflow.",
            {},
        };
    }
    if (!recovery_) {
        return {
            observation.request_id, false, false, false, true, ClickPhase::paused,
            "recovery_invalid", "The recovery observation state is unavailable.", {},
        };
    }

    ClickEvent event = observation_event_locked(observation);
    if (observation.request_id != recovery_->request_id) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "recovery_request_mismatch",
            "The frame does not belong to the explicit operator recovery.",
            std::move(event),
        };
    }
    if (observation.captured_at_100ns == 0) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "recovery_time_unavailable",
            "Recovery requires the captured frame time, not recognition completion time.",
            std::move(event),
        };
    }
    if (observation.captured_at_100ns <= recovery_->started_at_100ns) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "recovery_frame_not_after_start",
            "Recovery requires a frame captured after operator authorization.",
            std::move(event),
        };
    }
    if (observation.captured_at_100ns <= recovery_->last_capture_time) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "recovery_stale_time",
            "A newer recovery frame was already processed.", std::move(event),
        };
    }
    if (observation.state.version <= recovery_->last_state_version) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "recovery_stale_version",
            "The recovery frame does not carry a newer observed state version.",
            std::move(event),
        };
    }
    if (!observation.bottom_loading && observation.state.id.empty()) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_state_invalid",
            "A confirmed recovery state requires a non-empty state ID.", std::move(event),
        };
    }

    const auto window_error = validate_observed_window(
        &recovery_->target, observation.state.window,
        "recovery_window_mismatch",
        "The recovery frame came from a different window source.");
    if (window_error) {
        return {
            observation.request_id, false, false, false, false, phase_,
            window_error->code, window_error->what(), std::move(event),
        };
    }

    recovery_->last_capture_time = observation.captured_at_100ns;
    recovery_->last_state_version = observation.state.version;
    last_observation_capture_100ns_ = observation.captured_at_100ns;
    if (observation.bottom_loading) {
        return {
            observation.request_id, true, true, false, false, phase_,
            "recovery_loading",
            "Bottom loading is not a confirmed recovery state; observation remains active.",
            std::move(event),
        };
    }

    state_ = observation.state;
    closed_observation_ids_.insert(observation.request_id);
    recovery_.reset();
    paused_click_.reset();
    phase_ = ClickPhase::idle;
    pause_reason_ = ClickPauseReason::none;
    event.outcome = "recovered";
    return {
        observation.request_id, true, false, true, false, phase_,
        "recovered",
        "A fresh trusted frame established the state; automatic decisions may resume.",
        std::move(event),
    };
}

ClickObservationResult ClickWorkflow::observe_current_locked(
    const ClickObservation& observation) {
    if (closed_observation_ids_.contains(observation.request_id)) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "no_pending_observation",
            "The submitted observation request has already settled.", {},
        };
    }
    if (observation.request_id.empty()) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_id_invalid", "A non-empty observation ID is required.", {},
        };
    }
    if (observation.captured_at_100ns == 0) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_time_unavailable",
            "A current-state observation requires its frame capture time.", {},
        };
    }
    if (observation.state.id.empty() || observation.state.version == 0) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_state_invalid",
            "A current-state observation requires a non-empty ID and positive version.", {},
        };
    }

    const Window* expected = state_ ? &state_->window : nullptr;
    const auto window_error = validate_observed_window(
        expected, observation.state.window,
        "observation_window_mismatch",
        "A current-state update came from a different window source.");
    if (window_error) {
        return {
            observation.request_id, false, false, false, false, phase_,
            window_error->code, window_error->what(), {},
        };
    }
    if (state_ &&
        observation.captured_at_100ns <= last_observation_capture_100ns_) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_stale_time",
            "A newer current-state frame was already processed.", {},
        };
    }
    if (state_ && observation.state.version <= state_->version) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_stale_version",
            "A current-state update requires a newer state version.", {},
        };
    }
    if (observation.bottom_loading) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "bottom_loading_no_update",
            "A loading frame cannot become a confirmed decision state.", {},
        };
    }

    state_ = observation.state;
    last_observation_capture_100ns_ = observation.captured_at_100ns;
    closed_observation_ids_.insert(observation.request_id);
    ClickEvent event;
    event.request_id = observation.request_id;
    event.source_state_id = state_->id;
    event.source_state_version = state_->version;
    event.observed_state_id = state_->id;
    event.observed_state_version = state_->version;
    event.observed_at_100ns = observation.captured_at_100ns;
    event.outcome = "state_updated";
    return {
        observation.request_id, true, false, true, false, phase_,
        "state_updated", "The latest confirmed state was updated through observation.",
        std::move(event),
    };
}

ClickObservationResult ClickWorkflow::observe_pending_locked(
    const ClickObservation& observation) {
    ClickEvent event = observation_event_locked(observation);
    if (observation.request_id != event.request_id) {
        return {
            observation.request_id, false, true, false, false, phase_,
            "observation_request_mismatch",
            "The observation does not belong to the pending request.", std::move(event),
        };
    }
    if (observation.captured_at_100ns == 0) {
        return {
            observation.request_id, false, true, false, false, phase_,
            "observation_time_unavailable",
            "Recognition time cannot replace an unavailable frame capture time.", std::move(event),
        };
    }
    if (observation.captured_at_100ns <= event.submitted_at_100ns) {
        return {
            observation.request_id, false, true, false, false, phase_,
            "observation_not_after_submission",
            "The frame was captured no later than the successful input submission.", std::move(event),
        };
    }
    if (observation.captured_at_100ns <= pending_->last_capture_time) {
        return {
            observation.request_id, false, true, false, false, phase_,
            "observation_stale_time",
            "A newer observation was already processed for this pending request.", std::move(event),
        };
    }
    if (observation.state.version <= pending_->last_state_version) {
        return {
            observation.request_id, false, true, false, false, phase_,
            "observation_stale_version",
            "The observation state version is not newer than the pending state coordinate.",
            std::move(event),
        };
    }

    if (!observation.bottom_loading && observation.state.id.empty()) {
        return {
            observation.request_id, false, true, false, false, phase_,
            "observation_state_invalid",
            "Confirmation requires a non-empty state ID outside loading.", std::move(event),
        };
    }

    const auto window_error = validate_observed_window(
        &pending_->target, observation.state.window,
        "observation_window_mismatch",
        "The observed state belongs to a different window source.");
    if (window_error) {
        return {
            observation.request_id, false, true, false, false, phase_,
            window_error->code, window_error->what(), std::move(event),
        };
    }

    pending_->last_capture_time = observation.captured_at_100ns;
    pending_->last_state_version = observation.state.version;

    if (observation.bottom_loading) {
        if (observation.state.id == event.source_state_id) {
            state_ = observation.state;
            last_observation_capture_100ns_ = observation.captured_at_100ns;
        }
        return {
            observation.request_id, true, true, false, false, phase_,
            "bottom_loading",
            "The ordinary bottom loading indicator keeps confirmation pending.", std::move(event),
        };
    }
    if (observation.state.id == event.source_state_id) {
        state_ = observation.state;
        last_observation_capture_100ns_ = observation.captured_at_100ns;
        return {
            observation.request_id, true, true, false, false, phase_,
            "source_state",
            "The original confirmed state keeps confirmation pending.", std::move(event),
        };
    }
    if (observation.state.id == event.expected_state_id) {
        state_ = observation.state;
        last_observation_capture_100ns_ = observation.captured_at_100ns;
        pending_.reset();
        phase_ = ClickPhase::idle;
        closed_observation_ids_.insert(event.request_id);
        pause_reason_ = ClickPauseReason::none;
        event.outcome = "confirmed";
        return {
            observation.request_id, true, false, true, false, phase_,
            "confirmed", "The expected state was observed; confirmation is complete.",
            std::move(event),
        };
    }
    if (has_network_outcome(pending_->network_outcomes, event.source_state_id,
                            observation.state.id)) {
        state_ = observation.state;
        last_observation_capture_100ns_ = observation.captured_at_100ns;
        pending_.reset();
        phase_ = ClickPhase::idle;
        closed_observation_ids_.insert(event.request_id);
        pause_reason_ = ClickPauseReason::none;
        event.outcome = "network_outcome";
        return {
            observation.request_id, true, false, true, false, phase_,
            "network_outcome",
            "A trusted network outcome ended confirmation; the state machine handles the result.",
            std::move(event),
        };
    }

    event.outcome = "unexpected_state";
    pause_pending_locked(ClickPauseReason::unexpected_state, event);
    return {
        observation.request_id, true, false, true, true, phase_,
        "unexpected_state",
        "An unexpected state ended confirmation and paused the workflow.", std::move(event),
    };
}

ClickObservationResult ClickWorkflow::observe(const ClickObservation& observation) {
    std::lock_guard lock(mutex_);
    const auto now = clock_.now_100ns();
    if (expire_pending_locked(now)) {
        return {
            observation.request_id, false, false, true, true, phase_,
            "observation_timeout",
            "The five-second observation deadline elapsed before this frame could settle; "
            "the workflow is paused.",
            pause_event_.value_or(ClickEvent{}),
        };
    }
    if (observation.captured_at_100ns > now) {
        return {
            observation.request_id,
            false,
            phase_ == ClickPhase::pending_confirmation,
            false,
            phase_ == ClickPhase::paused,
            phase_,
            "observation_time_in_future",
            "The captured frame time is later than the workflow's current monotonic time.",
            observation_event_locked(observation),
        };
    }
    if (faulted_ || phase_ == ClickPhase::paused) {
        return {
            observation.request_id, false, false, false, true, phase_,
            "workflow_paused", "Observations cannot advance a paused or faulted workflow.", {},
        };
    }
    if (phase_ == ClickPhase::executing) {
        return {
            observation.request_id, false, false, false, false, phase_,
            "click_busy", "The click has not completed submission.", {},
        };
    }

    switch (phase_) {
    case ClickPhase::recovering:
        return observe_recovering_locked(observation);
    case ClickPhase::idle:
        return observe_current_locked(observation);
    case ClickPhase::pending_confirmation:
        return observe_pending_locked(observation);
    default:
        return {
            observation.request_id, false, false, false, false, phase_,
            "observation_rejected",
            "The workflow phase does not accept this observation.", {},
        };
    }
}

ClickDeadlineResult ClickWorkflow::poll() {
    std::lock_guard lock(mutex_);
    if (expire_pending_locked(clock_.now_100ns())) {
        return {
            true,
            phase_,
            "observation_timeout",
            "The five-second observation deadline elapsed; observation and automatic "
            "decisions must stop until explicit operator recovery.",
            pause_event_.value_or(ClickEvent{}),
        };
    }
    return {
        false,
        phase_,
        pending_ ? "deadline_not_reached" : "no_pending_observation",
        pending_ ? "The pending click remains inside its observation deadline."
                 : "No submitted click is waiting for confirmation.",
        {},
    };
}

ClickResumeResult ClickWorkflow::resume(
    const ClickAuthorizationId& operator_authorization_id) {
    ClickRequestId paused_event_request_id;
    {
        std::lock_guard lock(mutex_);
        if (faulted_) {
            return {
                false, phase_, paused_request_id_, {},
                "click_faulted",
                "A failed left-button release remains latched and cannot be cleared by recovery.",
            };
        }
        if (emergency_stop_.load()) {
            return {
                false, phase_, paused_request_id_, {},
                "emergency_stop",
                "Emergency stop blocks operator recovery and fresh observation.",
            };
        }
        if (!pause_event_ ||
            !recoverable_pause_locked(pause_event_->request_id)) {
            return {
                false, phase_, paused_request_id_, {},
                "workflow_not_paused",
                "Explicit recovery is available only after an observation timeout or "
                "unexpected state.",
            };
        }
        if (operator_authorization_id.empty()) {
            return {
                false, phase_, pause_event_->request_id, {},
                "operator_authorization_required",
                "A non-empty explicit operator authorization is required.",
            };
        }
        if (!resume_authority_) {
            return {
                false, phase_, pause_event_->request_id, {},
                "operator_authorization_unavailable",
                "No operator resume authority is attached to this workflow.",
            };
        }
        if (resume_authorization_in_progress_) {
            return {
                false, phase_, pause_event_->request_id, {},
                "operator_resume_busy",
                "Another explicit operator authorization check is already in progress.",
            };
        }

        paused_event_request_id = pause_event_->request_id;
        resume_authorization_in_progress_ = true;
    }

    std::string denial;
    bool authorized = false;
    try {
        authorized = resume_authority_->authorize_operator_resume(
            paused_event_request_id, operator_authorization_id, denial);
    } catch (const std::exception& error) {
        denial = error.what();
    } catch (...) {
        denial = "The operator resume authority threw a non-standard exception.";
    }

    std::lock_guard lock(mutex_);
    resume_authorization_in_progress_ = false;
    if (faulted_) {
        return {
            false, phase_, paused_request_id_, {},
            "click_faulted",
            "A button-release fault remains latched and cancels the pending authorization.",
        };
    }
    if (emergency_stop_.load()) {
        return {
            false, phase_, paused_event_request_id, {},
            "emergency_stop",
            "Emergency stop became active before recovery observation could start.",
        };
    }
    if (!recoverable_pause_locked(paused_event_request_id)) {
        return {
            false, phase_, paused_request_id_, {},
            "recovery_state_changed",
            "The recoverable pause changed while operator authorization was pending.",
        };
    }
    if (!authorized) {
        return {
            false, phase_, paused_event_request_id, {},
            "operator_resume_denied",
            denial.empty() ? "The operator resume authority rejected this request." : denial,
        };
    }

    const auto now = clock_.now_100ns();
    const auto recovery_start = std::max(now, last_observation_capture_100ns_);
    ClickRequestId recovery_id;
    do {
        recovery_id = make_recovery_request_id(paused_event_request_id, ++recovery_sequence_);
    } while (closed_observation_ids_.contains(recovery_id));
    recovery_ = RecoveryWindow{
        recovery_id,
        paused_click_->target,
        recovery_start,
        recovery_start,
        paused_click_->last_state_version,
    };
    paused_request_id_ = paused_event_request_id;
    phase_ = ClickPhase::recovering;
    return {
        true,
        phase_,
        paused_request_id_,
        recovery_id,
        "recovery_observation_required",
        "Operator recovery is authorized; capture and recognize a fresh frame before deciding.",
    };
}

ClickWorkflowStatus ClickWorkflow::status() const {
    std::lock_guard lock(mutex_);
    return status_locked();
}

ClickPhase ClickWorkflow::phase() const {
    std::lock_guard lock(mutex_);
    return phase_;
}

} // namespace stronghold
