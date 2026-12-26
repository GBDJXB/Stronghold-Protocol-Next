#pragma once

#include "stronghold/native_input.hpp"
#include "stronghold/state.hpp"

#include <array>

namespace stronghold {

enum class ProbeMode { Hover, Swipe };

struct ProbeOptions {
    ProbeMode mode;
    fs::path output, maa_root;
    std::optional<std::size_t> stop_after_moves;
};

ProbeOptions parse_probe_options(const std::vector<std::wstring>& arguments);

class ActionRequest {
public:
    void post(ClickMonotonicTime pressed_at) noexcept;
    std::optional<ClickMonotonicTime> take() noexcept;

private:
    std::atomic<ClickMonotonicTime> pressed_at_{0};
};

struct InputCall {
    enum class Kind { Press, Move, Release } kind;
    ClickMonotonicTime started_at, finished_at;
    ClientPoint point;
    InputReport report;
};

class SwipeRecorder final : public SwipeInput {
public:
    SwipeRecorder(SwipeInput& input, const ClickClock& clock, std::atomic_bool& emergency_stop,
                  std::optional<std::size_t> stop_after_moves);

    void clear() noexcept;
    std::span<const InputCall> calls() const noexcept;
    bool gesture_running() const noexcept;
    ClickMonotonicTime step_100ns() const noexcept override;
    InputReport press(const SwipeSubmission& submission) noexcept override;
    InputReport move(const SwipeSubmission& submission, ClientPoint point) noexcept override;
    InputReport release(const SwipeSubmission& submission) noexcept override;
    SwipeWait wait_until(ClickMonotonicTime deadline_100ns, const std::atomic_bool& stop) noexcept override;

private:
    ClickMonotonicTime timestamp() const noexcept;
    void record(InputCall call) noexcept;

    SwipeInput& input_;
    const ClickClock& clock_;
    std::atomic_bool& emergency_stop_;
    std::optional<std::size_t> stop_after_moves_;
    std::array<InputCall, kSwipeMaxMoves + 2> calls_{};
    std::size_t count_ = 0, applied_moves_ = 0;
    ClientPoint last_point_;
    std::atomic_bool gesture_running_{false};
};

struct ProbeEvent { std::string_view type; std::string json; };

struct ProbePorts {
    std::function<fs::path()> capture;
    std::function<LoadedCapture(const fs::path&)> load;
    std::function<Analysis(const fs::path&)> analyze;
    std::function<StateRecord(const Analysis&)> save;
    std::function<InputReport(ClientPoint)> hover;
    std::function<std::optional<ScreenPoint>()> cursor;
    // Returns early on an emergency stop.
    std::function<void(std::chrono::milliseconds)> wait;
    // Evidence is captured after the stop, so this one always waits.
    std::function<void(std::chrono::milliseconds)> wait_for_evidence;
    std::function<void(const ProbeEvent&)> emit;
};

enum class ProbeEnd { EmergencyStop, WorkflowPaused, TargetChanged };

const char* name(ProbeEnd end);
std::array<ClientPoint, 4> hover_points(std::int32_t client_width);
ProbeEnd run_probe(const Window& window, ProbeMode mode, ClickInput& input, SwipeRecorder& swipe,
                   ActionRequest& request, const std::atomic_bool& emergency_stop,
                   ClickClock& clock, const ProbePorts& ports);

} // namespace stronghold
