#pragma once

#include "stronghold/capture.hpp"

#include <atomic>
#include <compare>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace stronghold {

// Monotonic ticks in the same 100 ns domain as captured frame source timestamps.
using ClickMonotonicTime = std::uint64_t;
inline constexpr ClickMonotonicTime kClickObservationInterval100ns = 10'000'000;
inline constexpr ClickMonotonicTime kClickConfirmationTimeout100ns = 50'000'000;

class ClickClock {
public:
    virtual ~ClickClock() = default;
    virtual ClickMonotonicTime now_100ns() const = 0;
};

struct ClientPoint {
    std::int32_t x = 0;
    std::int32_t y = 0;

    bool operator==(const ClientPoint&) const = default;
};

struct ClickRequestIdTag;
struct ClickStateIdTag;
struct ClickTransitionIdTag;
struct ClickAuthorizationIdTag;

// Lightweight string IDs with distinct compile-time types. Raw strings may create
// a domain ID, but one domain ID can never be implicitly assigned to another.
template <class Tag>
class DomainId {
public:
    DomainId() = default;
    DomainId(std::string value) : value_(std::move(value)) {}
    DomainId(std::string_view value) : value_(value) {}
    DomainId(const char* value) : value_(value) {}

    const std::string& value() const noexcept { return value_; }
    bool empty() const noexcept { return value_.empty(); }
    auto operator<=>(const DomainId&) const = default;

private:
    std::string value_;
};

using ClickRequestId = DomainId<ClickRequestIdTag>;
using ClickStateId = DomainId<ClickStateIdTag>;
using ClickTransitionId = DomainId<ClickTransitionIdTag>;
using ClickAuthorizationId = DomainId<ClickAuthorizationIdTag>;

struct ClickRequestIdHash {
    std::size_t operator()(const ClickRequestId& id) const noexcept {
        return std::hash<std::string>{}(id.value());
    }
};

// Half-open client-area rectangle: [left, right) x [top, bottom).
struct ClientRect {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
};

enum class ClickAction {
    ordinary,
    paid,
};

struct ClickTransition {
    ClickTransitionId id;
    ClickStateId source_state;
    ClickStateId target_state;
    ClientRect allowed_region;
    ClickAction action = ClickAction::ordinary;
};

// A trusted state-machine edge for a non-click outcome, including network screens.
// Observation strings alone never select this path; the exact source/target edge must
// exist in the definition used for the admitted click.
struct TrustedNetworkOutcome {
    ClickStateId source_state;
    ClickStateId observed_state;
};

struct ConfirmedClickState {
    ClickStateId id;
    std::uint64_t version = 0;
    Window window;
    std::vector<ClickTransition> transitions;
    std::vector<TrustedNetworkOutcome> network_outcomes;
};

struct ClickRequest {
    ClickRequestId request_id;
    Window target;
    ClickStateId state_id;
    std::uint64_t state_version = 0;
    ClickTransitionId transition_id;
    std::optional<ClientPoint> client_point;
};

struct ClickObservation {
    // The pending request ID during confirmation, the recovery ID while recovering,
    // and a caller-unique ID for current-state observations.
    ClickRequestId request_id;
    // The complete trusted state snapshot recognized from the captured frame. Its
    // state version must increase for each accepted observation.
    ConfirmedClickState state;
    // Frame capture time, not recognition completion time, in ClickClock's domain.
    ClickMonotonicTime captured_at_100ns = 0;
    // True only for the ordinary bottom loading indicator known to the caller.
    bool bottom_loading = false;
};

enum class ClickPhase {
    idle,
    executing,
    pending_confirmation,
    recovering,
    paused,
};

enum class ClickPauseReason {
    none,
    observation_timeout,
    unexpected_state,
    input_fault,
};

struct ClickEvent {
    ClickRequestId request_id;
    ClickStateId source_state_id;
    std::uint64_t source_state_version = 0;
    ClickTransitionId transition_id;
    ClickStateId expected_state_id;
    // Present once the request supplies a point or a valid transition region
    // permits the default center to be derived.
    std::optional<ClientPoint> point;
    bool admitted = false;
    bool submitted = false;
    ClickMonotonicTime submitted_at_100ns = 0;
    std::optional<ClickStateId> observed_state_id;
    std::optional<std::uint64_t> observed_state_version;
    std::optional<ClickMonotonicTime> observed_at_100ns;
    std::string outcome;
};

struct ClickResult {
    ClickRequestId request_id;
    bool admitted = false;
    bool submitted = false;
    std::string code;
    std::string message;
    ClientPoint point;
    ClickPhase phase = ClickPhase::idle;
    ClickEvent event;
    // Set when this rejected admission first discovers and settles an unrelated
    // pending click's timeout. The attached event keeps the original request ID.
    std::optional<ClickEvent> workflow_event;
};

struct ClickObservationResult {
    ClickRequestId request_id;
    bool accepted = false;
    bool waiting = false;
    bool settled = false;
    bool paused = false;
    ClickPhase phase = ClickPhase::idle;
    std::string code;
    std::string message;
    ClickEvent event;
};

struct ClickWorkflowStatus {
    ClickPhase phase = ClickPhase::idle;
    ClickPauseReason pause_reason = ClickPauseReason::none;
    bool should_stop_observation = false;
    bool should_stop_automatic_decisions = false;
    bool input_enabled = false;
    std::optional<ClickRequestId> observation_request_id;
    std::optional<ClickRequestId> paused_request_id;
    std::optional<ClickMonotonicTime> confirmation_deadline_100ns;
    std::optional<ClickMonotonicTime> next_observation_at_100ns;
    ClickMonotonicTime observation_interval_100ns = kClickObservationInterval100ns;
};

struct ClickDeadlineResult {
    bool timed_out = false;
    ClickPhase phase = ClickPhase::idle;
    std::string code;
    std::string message;
    ClickEvent event;
};

struct ClickResumeResult {
    bool authorized = false;
    ClickPhase phase = ClickPhase::idle;
    ClickRequestId request_id;
    ClickRequestId recovery_request_id;
    std::string code;
    std::string message;
};

// This external boundary decides whether an operator explicitly authorized recovery.
// Observations, click requests, and strategy code cannot mint authorization through it.
class ClickResumeAuthority {
public:
    virtual ~ClickResumeAuthority() = default;
    virtual bool authorize_operator_resume(const ClickRequestId& timeout_request_id,
                                           const ClickAuthorizationId& authorization_id,
                                           std::string& reason) = 0;
};

struct ClickSubmission {
    // One immutable value is passed to both calls of an admitted down/up pair.
    const Window window;
    const ClientPoint point;
    const ClickRequestId request_id;
};

// For each admitted request the workflow attempts left_down exactly once. If left_down
// returns, it invokes exactly one matching left_up at the same target and point. A
// successful down must have committed a press. If down throws, it must not leave the
// button held. After a successful down the workflow always attempts up, including when
// emergency stop changes during input.
class ClickInput {
public:
    virtual ~ClickInput() = default;
    // Re-inspect the target immediately before input. The workflow checks identity,
    // geometry and usability again because the confirmed state may predate this call.
    virtual Window inspect_target(const Window& expected) = 0;
    virtual void left_down(const ClickSubmission& submission) = 0;
    virtual void left_up(const ClickSubmission& submission) = 0;
};

// The public click-workflow seam. All request validation and state transitions happen
// under one mutex; input sink and external operator-authority calls run after release.
class ClickWorkflow {
public:
    ClickWorkflow(ClickInput& input, const std::atomic_bool& emergency_stop, ClickClock& clock);
    ClickWorkflow(ClickInput& input, const std::atomic_bool& emergency_stop, ClickClock& clock,
                  ClickResumeAuthority& resume_authority);

    ClickResult click(const ClickRequest& request);
    // Current-state observations update the confirmed state only through this path.
    // While pending, original state and ordinary loading keep waiting. The selected
    // transition target confirms. A network result requires an exact
    // TrustedNetworkOutcome edge captured in the admitted click's source state.
    ClickObservationResult observe(const ClickObservation& observation);
    // Advances the monotonic deadline without requiring a frame. Timeout settles once.
    ClickDeadlineResult poll();
    // Starts fresh-frame recovery only after the injected operator authority approves
    // an observation timeout or unexpected-state pause.
    ClickResumeResult resume(const ClickAuthorizationId& operator_authorization_id);
    // Non-mutating snapshot that tells callers whether to keep observing or deciding.
    ClickWorkflowStatus status() const;
    ClickPhase phase() const;

private:
    struct PendingClick {
        ClickEvent event;
        std::vector<TrustedNetworkOutcome> network_outcomes;
        std::uint64_t last_state_version = 0;
        ClickMonotonicTime last_capture_time = 0;
        ClickMonotonicTime deadline_at_100ns = 0;
        Window target;
    };

    struct RecoveryWindow {
        ClickRequestId request_id;
        Window target;
        ClickMonotonicTime started_at_100ns = 0;
        ClickMonotonicTime last_capture_time = 0;
        std::uint64_t last_state_version = 0;
    };

    struct PausedClick {
        Window target;
        std::uint64_t last_state_version;
    };

    ClickInput& input_;
    const std::atomic_bool& emergency_stop_;
    ClickClock& clock_;
    ClickResumeAuthority* resume_authority_ = nullptr;
    mutable std::mutex mutex_;
    std::optional<ConfirmedClickState> state_;
    ClickPhase phase_ = ClickPhase::idle;
    ClickPauseReason pause_reason_ = ClickPauseReason::none;
    std::optional<PendingClick> pending_;
    std::optional<RecoveryWindow> recovery_;
    std::optional<PausedClick> paused_click_;
    std::optional<ClickEvent> pause_event_;
    ClickRequestId paused_request_id_;
    std::unordered_set<ClickRequestId, ClickRequestIdHash> closed_observation_ids_;
    ClickMonotonicTime last_observation_capture_100ns_ = 0;
    std::uint64_t recovery_sequence_ = 0;
    bool resume_authorization_in_progress_ = false;
    bool faulted_ = false;

    bool expire_pending_locked(ClickMonotonicTime now);
    void pause_pending_locked(ClickPauseReason reason, const ClickEvent& event);
    bool recoverable_pause_locked(const ClickRequestId& expected_request_id) const;
    ClickEvent observation_event_locked(const ClickObservation& observation) const;
    ClickObservationResult observe_recovering_locked(const ClickObservation& observation);
    ClickObservationResult observe_current_locked(const ClickObservation& observation);
    ClickObservationResult observe_pending_locked(const ClickObservation& observation);
    ClickWorkflowStatus status_locked() const;
};

} // namespace stronghold
