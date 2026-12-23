#include "stronghold/live_observation.hpp"

#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

namespace stronghold {
namespace {
bool same_process(const Window& a, const Window& b) {
    if (a.hwnd != b.hwnd || a.pid != b.pid) return false;
    // The creation time is unknown when Windows limits access to the process.
    return a.process_created == 0 || b.process_created == 0 || a.process_created == b.process_created;
}

const char* name(DropReason reason) {
    return reason == DropReason::QueueFull ? "queue_full" : "source_time_not_increasing";
}

std::string path_json(const fs::path& path) { return quote_json(utf8(path.wstring())); }

std::string error_fields(const std::string& code, const std::string& message) {
    return ",\"error\":{\"code\":" + quote_json(code) + ",\"message\":" + quote_json(message) + "}";
}

class Observer {
public:
    Observer(const fs::path& output, const ObservePolicy& policy, const ObservePorts& ports)
        : output_(output), policy_(policy), ports_(ports), pending_(policy.queue_capacity) {}

    void run(std::stop_token outside) {
        const std::stop_callback forward(outside, [this] { stop_.request_stop(); });
        {
            const std::jthread capturing([this] { guard([this] { capture_frames(); }); });
            guard([this] { recognize_frames(); });
        }
        if (failure_) std::rethrow_exception(failure_);
    }

private:
    // The first exception ends both loops.
    template <class Loop> void guard(Loop loop) {
        try {
            loop();
        } catch (...) {
            const std::lock_guard lock(failure_mutex_);
            if (!failure_) failure_ = std::current_exception();
        }
        stop_.request_stop();
    }

    void emit(const ObserveEvent& event) {
        const std::lock_guard lock(emit_mutex_);
        ports_.emit(event);
    }

    void capture_frames() {
        std::optional<Window> source;
        fs::path session;
        int failures = 0;
        while (!stop_.stop_requested()) {
            auto next = ports_.now() + policy_.interval;
            std::optional<SavedCapture> saved;
            std::optional<CaptureUnavailable> unavailable;
            try {
                const auto window = ports_.select();
                if (!source || !same_process(*source, window)) session = output_ / wide(unique_id());
                source = window;
                saved = ports_.capture(window, session / L"captures");
            } catch (const AdmissionError& error) {
                next = ports_.now() + error.retry_after;
            } catch (const Error& error) {
                if (is_storage_failure(error)) throw;
                next = ports_.now() + policy_.retry_delay;
                if (++failures == policy_.failures_before_unavailable)
                    unavailable = CaptureUnavailable{failures, error.code, error.what()};
            }
            if (unavailable) emit(*unavailable);
            if (saved) {
                if (failures >= policy_.failures_before_unavailable) emit(CaptureRecovered{});
                failures = 0;
                enqueue({session, saved->directory});
            }
            ports_.wait_until(next, stop_.get_token());
        }
    }

    void enqueue(PendingFrame frame) {
        std::size_t dropped = 0;
        {
            const std::lock_guard lock(pending_mutex_);
            dropped = pending_.push(std::move(frame));
        }
        pending_changed_.notify_one();
        if (dropped) emit(FramesDropped{dropped, DropReason::QueueFull});
    }

    // Frames that are still queued at a stop are already archived and stay unrecognized.
    std::optional<PendingFrame> next_frame() {
        std::unique_lock lock(pending_mutex_);
        pending_changed_.wait(lock, stop_.get_token(), [this] { return !pending_.empty(); });
        if (stop_.stop_requested()) return std::nullopt;
        return pending_.pop();
    }

    void recognize_frames() {
        fs::path session;
        SynthesisState state;
        std::optional<std::int64_t> latest;
        while (const auto pending = next_frame()) {
            if (pending->session != session) {
                session = pending->session;
                state = {};
                latest.reset();
            }
            const auto analysis = analyze(*pending);
            if (!analysis) continue;
            const auto time = analysis->source.capture.frame.source_time_100ns;
            if (time <= 0) {
                emit(FrameFailed{session, pending->capture, "source_time_unavailable", "The frame has no source time."});
                continue;
            }
            // Replay orders records by time, so a late frame would replay in a different order.
            if (latest && time <= *latest) {
                emit(FramesDropped{1, DropReason::SourceTimeNotIncreasing});
                continue;
            }
            latest = time;

            auto frame = admit(ports_.save(*analysis, session / L"states"));
            if (!frame) throw Error("state_invalid", "The saved state record has no source time.");
            const auto first_note = state.notes.size();
            state = step(std::move(state), *frame, policy_.synthesis);
            const auto now = ports_.source_clock();
            const auto age = time <= now ? std::optional(static_cast<double>(now - time) / 10000.0) : std::nullopt;
            emit(FrameObserved{session, pending->capture, std::move(*frame), state, first_note, age});
        }
    }

    std::optional<Analysis> analyze(const PendingFrame& pending) {
        FrameFailed failed{pending.session, pending.capture, "internal_error", "Unexpected local system failure."};
        try {
            return ports_.analyze(pending.capture);
        } catch (const Error& error) {
            failed.code = error.code;
            failed.message = error.what();
        } catch (const std::exception&) {
            // System messages may not be valid UTF-8.
        }
        emit(failed);
        return std::nullopt;
    }

    const fs::path& output_;
    const ObservePolicy& policy_;
    const ObservePorts& ports_;
    std::stop_source stop_;
    std::mutex pending_mutex_, emit_mutex_, failure_mutex_;
    std::condition_variable_any pending_changed_;
    PendingFrames pending_;
    std::exception_ptr failure_;
};
}

PendingFrames::PendingFrames(std::size_t capacity) : capacity_(capacity) {
    if (capacity == 0) throw Error("invalid_argument", "The queue must hold at least one frame.");
}

std::size_t PendingFrames::push(PendingFrame frame) {
    std::size_t dropped = 0;
    if (frames_.size() >= capacity_) {
        dropped = frames_.size();
        frames_.clear();
    }
    frames_.push_back(std::move(frame));
    return dropped;
}

std::optional<PendingFrame> PendingFrames::pop() {
    if (frames_.empty()) return std::nullopt;
    auto frame = std::move(frames_.front());
    frames_.pop_front();
    return frame;
}

std::string observe_event_json(const ObserveEvent& event) {
    return std::visit([](const auto& value) -> std::string {
        using Event = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Event, FrameObserved>) {
            return "{\"type\":\"frame\",\"session\":" + path_json(value.session) +
                ",\"capture\":" + path_json(value.capture) +
                ",\"frame_age_ms\":" + (value.age_ms ? std::to_string(*value.age_ms) : "null") + "," +
                synthesis_fields_json(value.frame, value.state, value.first_note) + "}";
        } else if constexpr (std::is_same_v<Event, FrameFailed>) {
            return "{\"type\":\"frame_failed\",\"session\":" + path_json(value.session) +
                ",\"capture\":" + path_json(value.capture) + error_fields(value.code, value.message) + "}";
        } else if constexpr (std::is_same_v<Event, FramesDropped>) {
            return "{\"type\":\"frames_dropped\",\"count\":" + std::to_string(value.count) +
                ",\"reason\":" + quote_json(name(value.reason)) + "}";
        } else if constexpr (std::is_same_v<Event, CaptureUnavailable>) {
            return "{\"type\":\"capture_unavailable\",\"failures\":" + std::to_string(value.failures) +
                error_fields(value.code, value.message) + "}";
        } else {
            return "{\"type\":\"capture_recovered\"}";
        }
    }, event);
}

void wait_until_or_stop(std::chrono::steady_clock::time_point time, std::stop_token stop) {
    std::mutex mutex;
    std::condition_variable_any stopped;
    std::unique_lock lock(mutex);
    stopped.wait_until(lock, stop, time, [] { return false; });
}

void observe(const fs::path& output, const ObservePolicy& policy, const ObservePorts& ports, std::stop_token stop) {
    Observer(output, policy, ports).run(stop);
}
}
