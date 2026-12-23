#pragma once

#include "stronghold/session_replay.hpp"
#include "stronghold/state.hpp"

#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <variant>

namespace stronghold {
struct ObservePolicy {
    std::chrono::milliseconds interval{1000};
    std::size_t queue_capacity = 3;
    int failures_before_unavailable = 3;
    std::chrono::milliseconds retry_delay{1000};
    SynthesisPolicy synthesis;
};

// A saved capture waiting for recognition.
struct PendingFrame {
    fs::path session, capture;
};

class PendingFrames {
public:
    explicit PendingFrames(std::size_t capacity);
    // A full queue is emptied before the new frame enters. Returns the number of dropped frames.
    std::size_t push(PendingFrame frame);
    std::optional<PendingFrame> pop();
    bool empty() const { return frames_.empty(); }
private:
    std::size_t capacity_;
    std::deque<PendingFrame> frames_;
};

struct FrameObserved {
    fs::path session, capture;
    FrameObservation frame;
    SynthesisState state;
    std::size_t first_note = 0;    // earlier notes belong to earlier frames
    std::optional<double> age_ms;  // at the time of the event; unknown when the clock cannot tell
};
struct FrameFailed {
    fs::path session, capture;
    std::string code, message;
};
enum class DropReason { QueueFull, SourceTimeNotIncreasing };
struct FramesDropped {
    std::size_t count = 0;
    DropReason reason = DropReason::QueueFull;
};
struct CaptureUnavailable {
    int failures = 0;
    std::string code, message;  // of the latest failure
};
struct CaptureRecovered {};
using ObserveEvent = std::variant<FrameObserved, FrameFailed, FramesDropped, CaptureUnavailable, CaptureRecovered>;
std::string observe_event_json(const ObserveEvent& event);

void wait_until_or_stop(std::chrono::steady_clock::time_point time, std::stop_token stop);

// select and capture run on the capture thread; analyze and save run on the thread that calls observe.
// emit is called from both threads, one call at a time.
struct ObservePorts {
    std::function<Window()> select;
    std::function<SavedCapture(const Window&, const fs::path& output)> capture;
    std::function<Analysis(const fs::path& capture)> analyze;
    std::function<StateRecord(const Analysis&, const fs::path& output)> save;
    std::function<void(const ObserveEvent&)> emit;
    // Returns when the time has come or a stop is requested.
    std::function<void(std::chrono::steady_clock::time_point, std::stop_token)> wait_until = wait_until_or_stop;
    std::function<std::chrono::steady_clock::time_point()> now = [] { return std::chrono::steady_clock::now(); };
    std::function<std::int64_t()> source_clock = monotonic_100ns;  // same clock as Frame::source_time_100ns
};

// Observes until a stop is requested. Each game process gets a new session directory below output, with the
// images in captures and the state records in states. A failure to store data ends the observation and is rethrown.
void observe(const fs::path& output, const ObservePolicy& policy, const ObservePorts& ports, std::stop_token stop);
}
