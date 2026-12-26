#include "stronghold/swipe_probe.hpp"

#include "stronghold/confirmed_state.hpp"
#include "stronghold/press_recheck.hpp"
#include "stronghold/session_replay.hpp"

#include <algorithm>

namespace stronghold {
namespace {

constexpr std::array<ClientPoint, 4> kHoverReference{{{1370, 132}, {550, 132}, {540, 100}, {1380, 160}}};
constexpr ClickMonotonicTime kRequestLifetime = 3000 * k100nsPerMs;
constexpr ClickMonotonicTime kPressFrameLifetime = 1000 * k100nsPerMs;
constexpr auto kCaptureRetryDelay = std::chrono::milliseconds(500);

const char* name(ClickPhase phase) {
    switch (phase) {
    case ClickPhase::idle: return "idle";
    case ClickPhase::executing: return "executing";
    case ClickPhase::pending_confirmation: return "pending_confirmation";
    case ClickPhase::recovering: return "recovering";
    case ClickPhase::paused: return "paused";
    }
    return "";
}

const char* name(ClickPauseReason reason) {
    switch (reason) {
    case ClickPauseReason::none: return "none";
    case ClickPauseReason::observation_timeout: return "observation_timeout";
    case ClickPauseReason::unexpected_state: return "unexpected_state";
    case ClickPauseReason::input_fault: return "input_fault";
    case ClickPauseReason::input_interrupted: return "input_interrupted";
    }
    return "";
}

const char* name(InputOutcome outcome) {
    switch (outcome) {
    case InputOutcome::applied: return "applied";
    case InputOutcome::not_applied: return "not_applied";
    case InputOutcome::unknown: return "unknown";
    }
    return "";
}

const char* name(InputCall::Kind kind) {
    switch (kind) {
    case InputCall::Kind::Press: return "Press";
    case InputCall::Kind::Move: return "Move";
    case InputCall::Kind::Release: return "Release";
    }
    return "";
}

const char* boolean_json(bool value) { return value ? "true" : "false"; }

std::string path_json(const fs::path& path) { return quote_json(utf8(path.wstring())); }

std::string point_json(std::int64_t x, std::int64_t y) {
    return "{\"x\":" + std::to_string(x) + ",\"y\":" + std::to_string(y) + "}";
}

std::string point_json(ClientPoint point) { return point_json(point.x, point.y); }

std::string cursor_json(const std::optional<ScreenPoint>& point) {
    return point ? point_json(point->x, point->y) : "null";
}

std::string time_json(ClickMonotonicTime time) { return quote_json(std::to_string(time)); }

std::string number_json(std::optional<double> value) {
    return value ? std::to_string(*value) : "null";
}

std::optional<double> age_ms(ClickMonotonicTime now, std::int64_t source) {
    if (source <= 0 || static_cast<ClickMonotonicTime>(source) > now)
        return std::nullopt;
    return static_cast<double>(now - static_cast<ClickMonotonicTime>(source)) / k100nsPerMs;
}

std::string view_json(const std::optional<ViewPositionId>& view) {
    return view ? quote_json(view->value()) : "null";
}

std::string state_json(const std::optional<ConfirmedClickState>& state) {
    if (!state)
        return "null";
    std::string swipes;
    for (const auto& swipe : state->swipe_transitions) {
        if (!swipes.empty())
            swipes += ',';
        swipes += quote_json(swipe.id.value());
    }
    return "{\"id\":" + quote_json(state->id.value()) + ",\"version\":" + std::to_string(state->version) +
           ",\"view_position\":" + view_json(state->view_position) + ",\"swipes\":[" + swipes + "]}";
}

std::string error_fields(const Error& error) {
    return ",\"error\":{\"code\":" + quote_json(error.code) +
           ",\"message\":" + quote_json(error.what()) + "}";
}

std::string swipe_fields(const SwipeResult& result, const SwipePath& path,
                         std::int64_t recheck_time, std::span<const InputCall> calls) {
    std::optional<double> press_age;
    std::string calls_json;
    for (const auto& call : calls) {
        if (call.kind == InputCall::Kind::Press)
            press_age = age_ms(call.finished_at, recheck_time);
        if (!calls_json.empty())
            calls_json += ',';
        calls_json += "{\"kind\":" + quote_json(name(call.kind)) +
            ",\"started_at_100ns\":" + time_json(call.started_at) +
            ",\"finished_at_100ns\":" + time_json(call.finished_at) +
            ",\"point\":" + point_json(call.point) + ",\"outcome\":" + quote_json(name(call.report.outcome)) +
            ",\"code\":" + quote_json(std::string(call.report.code)) + "}";
    }
    const auto& trace = *result.event.swipe;
    return ",\"request_id\":" + quote_json(result.request_id.value()) +
        ",\"code\":" + quote_json(result.code) + ",\"message\":" + quote_json(result.message) +
        ",\"phase\":" + quote_json(name(result.phase)) +
        ",\"admitted\":" + boolean_json(result.admitted) + ",\"submitted\":" + boolean_json(result.submitted) +
        ",\"submitted_at_100ns\":" + time_json(result.event.submitted_at_100ns) +
        ",\"trace\":{\"transition_id\":" + quote_json(trace.transition_id.value()) +
        ",\"planned_moves\":" + std::to_string(trace.planned_moves) +
        ",\"applied_moves\":" + std::to_string(trace.applied_moves) +
        ",\"skipped_moves\":" + std::to_string(trace.skipped_moves) +
        ",\"last_applied_point\":" + (trace.last_applied_point ? point_json(*trace.last_applied_point) : "null") +
        ",\"press\":" + quote_json(name(trace.press)) +
        ",\"release\":" + (trace.release ? quote_json(name(*trace.release)) : "null") +
        ",\"baseline_view\":" + view_json(trace.baseline_view) + ",\"observed_view\":" + view_json(trace.observed_view) +
        ",\"interrupt_code\":" + quote_json(std::string(trace.interrupt_code)) +
        "},\"path\":{\"start\":" + point_json(path.start) + ",\"end\":" + point_json(path.end) +
        "},\"press_age_ms\":" + number_json(press_age) + ",\"calls\":[" + calls_json + "]";
}

class DenyResume final : public ClickResumeAuthority {
public:
    bool authorize_operator_resume(const ClickRequestId&, const ClickAuthorizationId&, std::string&) override {
        return false;
    }
};

struct CapturedFrame {
    fs::path path;
    std::optional<ScreenPoint> before, after;
};

bool target_changed(const Error& error) {
    return error.code == "window_changed" || error.code == "window_closed";
}

class Probe {
public:
    Probe(const Window& window, ProbeMode mode, ClickInput& input, SwipeRecorder& swipe,
          ActionRequest& request, const std::atomic_bool& stop, ClickClock& clock, const ProbePorts& ports)
        : window_(window), mode_(mode), swipe_(swipe), request_(request), stop_(stop), clock_(clock),
          ports_(ports), workflow_(input, swipe, stop, clock, deny_resume_), points_(hover_points(window.width)) {}

    ProbeEnd run() {
        for (;;) {
            if (const auto end = finish_if_stopped())
                return *end;

            std::optional<CapturedFrame> capture;
            std::optional<Analysis> analysis;
            std::optional<ConfirmedClickState> state;
            std::optional<std::string> observe_code;
            auto retry = std::chrono::milliseconds::zero();
            bool changed = false;
            try {
                capture = capture_frame();
            } catch (const AdmissionError& error) {
                // Nothing was observed yet, so a waiting request stays for the frame that follows.
                ports_.wait(error.retry_after);
                continue;
            } catch (const Error& error) {
                if (is_storage_failure(error))
                    throw;
                changed = target_changed(error);
                emit("capture_failed", error_fields(error));
                retry = kCaptureRetryDelay;
            }
            if (capture)
                analysis = analyze(capture->path);
            if (analysis) {
                const auto frame = admit(ports_.save(*analysis));
                if (!frame)
                    throw Error("state_invalid", "The saved state record has no source time.");
                const auto first_note = synthesis_.notes.size();
                synthesis_ = step(std::move(synthesis_), *frame, {});
                state = confirmed_state(window_, *frame, synthesis_);
                if (state) {
                    auto id = workflow_.status().observation_request_id;
                    if (!id)
                        id = unique_id();
                    const auto source = analysis->source.capture.frame.source_time_100ns;
                    observe_code = workflow_.observe({*id, *state, static_cast<ClickMonotonicTime>(source)}).code;
                }
                workflow_.poll();
                emit_frame(*capture, *frame, state, observe_code, first_note);
            } else {
                workflow_.poll();
            }

            if (const auto end = finish_if_stopped(changed))
                return *end;
            if (retry > std::chrono::milliseconds::zero())
                ports_.wait(retry);
            if (const auto end = finish_if_stopped())
                return *end;

            const auto pressed = request_.take();
            if (!pressed)
                continue;
            if (const auto* reason = drop_reason(*pressed, state, observe_code)) {
                drop(*pressed, reason);
                continue;
            }
            const auto rechecked = recheck(analysis->source.capture, *pressed);
            if (const auto end = finish_if_stopped(rechecked.changed))
                return *end;
            if (rechecked.source_time) {
                if (request_expired(*pressed)) {
                    drop(*pressed, "request_expired");
                    continue;
                }
                // Emitting the recheck can block on the log file.
                const auto age = age_ms(clock_.now_100ns(), *rechecked.source_time);
                if (!age || *age > kMaxPressFrameAgeMs) {
                    drop(*pressed, "recheck_stale");
                    continue;
                }
                const auto press_by = std::min(static_cast<ClickMonotonicTime>(*rechecked.source_time) + kPressFrameLifetime,
                                               *pressed + kRequestLifetime);
                act(*state, *rechecked.source_time, press_by);
                if (const auto end = finish_if_stopped())
                    return *end;
            }
            if (rechecked.retry > std::chrono::milliseconds::zero())
                ports_.wait(rechecked.retry);
        }
    }

private:
    struct Rechecked {
        std::optional<std::int64_t> source_time;
        bool changed = false;
        std::chrono::milliseconds retry{};
    };

    void emit(std::string_view type, const std::string& fields) const {
        ports_.emit({type, "{\"type\":" + quote_json(std::string(type)) +
                           ",\"at_100ns\":" + time_json(clock_.now_100ns()) + fields + "}"});
    }

    CapturedFrame capture_frame() const {
        const auto before = ports_.cursor();
        auto path = ports_.capture();
        return {std::move(path), before, ports_.cursor()};
    }

    std::optional<Analysis> analyze(const fs::path& path) const {
        try {
            auto analysis = ports_.analyze(path);
            if (analysis.source.capture.frame.source_time_100ns <= 0)
                throw Error("source_time_unavailable", "The frame has no source time.");
            return analysis;
        } catch (const Error& error) {
            emit("frame_failed", ",\"capture\":" + path_json(path) + error_fields(error));
        } catch (const std::exception&) {
            emit("frame_failed", ",\"capture\":" + path_json(path) +
                error_fields(Error("internal_error", "Unexpected local system failure.")));
        }
        return std::nullopt;
    }

    void emit_frame(const CapturedFrame& capture, const FrameObservation& frame,
                    const std::optional<ConfirmedClickState>& state,
                    const std::optional<std::string>& observe_code, std::size_t first_note) const {
        const auto status = workflow_.status();
        emit("frame", ",\"capture\":" + path_json(capture.path) +
             ",\"frame_age_ms\":" + number_json(age_ms(clock_.now_100ns(), frame.captured_at.qpc_100ns)) +
             ",\"cursor_before\":" + cursor_json(capture.before) + ",\"cursor_after\":" + cursor_json(capture.after) +
             ",\"state\":" + state_json(state) + ",\"observe\":" + (observe_code ? quote_json(*observe_code) : "null") +
             ",\"phase\":" + quote_json(name(status.phase)) + ",\"pause_reason\":" + quote_json(name(status.pause_reason)) +
             "," + synthesis_fields_json(frame, synthesis_, first_note));
    }

    std::optional<ProbeEnd> finish_if_stopped(bool changed = false) const {
        if (changed)
            return ProbeEnd::TargetChanged;
        const bool stopped = stop_.load();
        if (!stopped && workflow_.phase() != ClickPhase::paused)
            return std::nullopt;
        for (int index = 1; index <= 2; ++index)
            evidence(index);
        return stopped || stop_.load() ? ProbeEnd::EmergencyStop : ProbeEnd::WorkflowPaused;
    }

    void evidence(int index) const {
        const auto prefix = ",\"index\":" + std::to_string(index);
        std::optional<CapturedFrame> capture;
        try {
            try {
                capture = capture_frame();
            } catch (const AdmissionError& error) {
                ports_.wait_for_evidence(std::clamp(error.retry_after, std::chrono::milliseconds::zero(), kCaptureRetryDelay));
                capture = capture_frame();
            }
        } catch (const Error& error) {
            emit("evidence", prefix + error_fields(error));
            return;
        } catch (const std::exception&) {
            emit("evidence", prefix + error_fields(Error("internal_error", "Unexpected local system failure.")));
            return;
        }
        emit("evidence", prefix + ",\"capture\":" + path_json(capture->path) +
             ",\"cursor_before\":" + cursor_json(capture->before) + ",\"cursor_after\":" + cursor_json(capture->after));
    }

    bool request_expired(ClickMonotonicTime pressed) const {
        const auto now = clock_.now_100ns();
        return pressed <= now && now - pressed > kRequestLifetime;
    }

    const char* drop_reason(ClickMonotonicTime pressed, const std::optional<ConfirmedClickState>& state,
                            const std::optional<std::string>& observe_code) const {
        if (request_expired(pressed))
            return "request_expired";
        if (workflow_.phase() != ClickPhase::idle)
            return "workflow_busy";
        if (!state || observe_code != "state_updated")
            return "frame_not_accepted";
        if (state->swipe_transitions.empty())
            return "no_swipe_available";
        return nullptr;
    }

    void drop(ClickMonotonicTime pressed, const std::string& reason) const {
        emit("request_dropped", ",\"reason\":" + quote_json(reason) + ",\"pressed_at_100ns\":" + time_json(pressed));
    }

    void emit_recheck(const fs::path& path, const std::optional<PressRecheck>& result, std::int64_t source) const {
        emit("recheck", ",\"capture\":" + (path.empty() ? "null" : path_json(path)) +
             ",\"outcome\":" + quote_json(result ? name(result->outcome) : "unavailable") +
             ",\"age_ms\":" + number_json(result ? result->age_ms : std::nullopt) +
             ",\"strip_difference\":" + number_json(result ? result->strip_difference : std::nullopt) +
             ",\"source_time_100ns\":" + (source > 0 ? time_json(static_cast<ClickMonotonicTime>(source)) : "null"));
    }

    Rechecked recheck(const Capture& confirmed, ClickMonotonicTime pressed) const {
        fs::path path;
        while (!stop_.load()) {
            try {
                path = ports_.capture();
                break;
            } catch (const AdmissionError& error) {
                ports_.wait(error.retry_after);
                if (request_expired(pressed)) {
                    drop(pressed, "request_expired");
                    return {};
                }
            } catch (const Error& error) {
                if (is_storage_failure(error))
                    throw;
                const bool changed = target_changed(error);
                emit("capture_failed", error_fields(error));
                emit_recheck({}, {}, 0);
                drop(pressed, "recheck_unavailable");
                return {{}, changed, kCaptureRetryDelay};
            }
        }
        if (path.empty())
            return {};

        std::int64_t source = 0;
        std::optional<PressRecheck> result;
        try {
            const auto latest = ports_.load(path);
            source = latest.capture.frame.source_time_100ns;
            if (!same_source(window_, confirmed.window))
                result = PressRecheck{RecheckOutcome::SourceChanged, {}, {}};
            else
                result = recheck_before_press(confirmed, latest.capture, static_cast<std::int64_t>(clock_.now_100ns()));
        } catch (const Error& error) {
            emit("frame_failed", ",\"capture\":" + path_json(path) + error_fields(error));
        } catch (const std::exception&) {
            emit("frame_failed", ",\"capture\":" + path_json(path) +
                 error_fields(Error("internal_error", "Unexpected local system failure.")));
        }
        emit_recheck(path, result, source);
        if (!result) {
            drop(pressed, "recheck_unavailable");
            return {};
        }
        if (result->outcome != RecheckOutcome::Passed) {
            drop(pressed, std::string("recheck_") + name(result->outcome));
            return {};
        }
        return {source};
    }

    void act(const ConfirmedClickState& state, std::int64_t recheck_time, ClickMonotonicTime press_by) {
        if (mode_ == ProbeMode::Hover) {
            const auto point = points_[next_hover_];
            const auto report = ports_.hover(point);
            emit("hover", ",\"index\":" + std::to_string(next_hover_ + 1) +
                 ",\"reference\":" + point_json(kHoverReference[next_hover_]) + ",\"point\":" + point_json(point) +
                 ",\"screen_point\":" + point_json(static_cast<std::int64_t>(window_.left) + point.x,
                                                  static_cast<std::int64_t>(window_.top) + point.y) +
                 ",\"outcome\":" + quote_json(name(report.outcome)) + ",\"code\":" + quote_json(std::string(report.code)));
            if (report.outcome == InputOutcome::applied)
                next_hover_ = (next_hover_ + 1) % points_.size();
        } else {
            const auto& transition = state.swipe_transitions.front();
            swipe_.clear();
            const auto result = workflow_.swipe({unique_id(), window_, state.id, state.version, transition.id, press_by});
            emit("swipe", swipe_fields(result, transition.path, recheck_time, swipe_.calls()));
        }
    }

    const Window& window_;
    ProbeMode mode_;
    SwipeRecorder& swipe_;
    ActionRequest& request_;
    const std::atomic_bool& stop_;
    ClickClock& clock_;
    const ProbePorts& ports_;
    DenyResume deny_resume_;
    ClickWorkflow workflow_;
    SynthesisState synthesis_;
    std::array<ClientPoint, 4> points_;
    std::size_t next_hover_ = 0;
};

} // namespace

ProbeOptions parse_probe_options(const std::vector<std::wstring>& arguments) {
    ProbeOptions options{};
    std::optional<ProbeMode> mode;
    for (std::size_t i = 0; i < arguments.size(); i += 2) {
        const auto& key = arguments[i];
        if (i + 1 == arguments.size())
            throw Error("invalid_argument", "Every probe option requires a value.");
        const auto& value = arguments[i + 1];
        if (key == L"--mode" && !mode && (value == L"hover" || value == L"swipe")) {
            mode = value == L"hover" ? ProbeMode::Hover : ProbeMode::Swipe;
        } else if (key == L"--output" && options.output.empty()) {
            options.output = value;
        } else if (key == L"--maa-root" && options.maa_root.empty()) {
            options.maa_root = value;
        } else if (key == L"--stop-after-moves" && !options.stop_after_moves && !value.empty()) {
            std::size_t count = 0;
            for (const auto digit : value) {
                if (digit < L'0' || digit > L'9')
                    throw Error("invalid_argument", "--stop-after-moves requires a decimal move count.");
                count = count * 10 + static_cast<std::size_t>(digit - L'0');
                if (count > kSwipeMaxMoves)
                    throw Error("invalid_argument", "--stop-after-moves exceeds the maximum move count.");
            }
            options.stop_after_moves = count;
        } else {
            throw Error("invalid_argument", "Unknown, repeated, or invalid probe option.");
        }
        if ((key == L"--output" && !options.output.is_absolute()) ||
            (key == L"--maa-root" && !options.maa_root.is_absolute()))
            throw Error("invalid_argument", "Probe paths must be absolute.");
    }
    if (!mode || options.output.empty() || options.maa_root.empty() ||
        (*mode == ProbeMode::Hover && options.stop_after_moves))
        throw Error("invalid_argument", "Probe requires --mode, --output, and --maa-root; only swipe can stop after moves.");
    options.mode = *mode;
    return options;
}

void ActionRequest::post(ClickMonotonicTime pressed_at) noexcept { pressed_at_.store(pressed_at); }

std::optional<ClickMonotonicTime> ActionRequest::take() noexcept {
    const auto pressed = pressed_at_.exchange(0);
    return pressed ? std::optional{pressed} : std::nullopt;
}

SwipeRecorder::SwipeRecorder(SwipeInput& input, const ClickClock& clock, std::atomic_bool& emergency_stop,
                             std::optional<std::size_t> stop_after_moves)
    : input_(input), clock_(clock), emergency_stop_(emergency_stop), stop_after_moves_(stop_after_moves) {}

void SwipeRecorder::clear() noexcept { count_ = 0; }

std::span<const InputCall> SwipeRecorder::calls() const noexcept { return {calls_.data(), count_}; }

bool SwipeRecorder::gesture_running() const noexcept { return gesture_running_.load(); }

ClickMonotonicTime SwipeRecorder::step_100ns() const noexcept { return input_.step_100ns(); }

ClickMonotonicTime SwipeRecorder::timestamp() const noexcept {
    try {
        return clock_.now_100ns();
    } catch (...) {
        return 0;
    }
}

void SwipeRecorder::record(InputCall call) noexcept {
    if (count_ < calls_.size())
        calls_[count_++] = call;
}

InputReport SwipeRecorder::press(const SwipeSubmission& submission) noexcept {
    applied_moves_ = 0;
    last_point_ = submission.transition.path.start;
    gesture_running_.store(true);
    const auto start = timestamp();
    const auto report = input_.press(submission);
    if (report.outcome == InputOutcome::applied && stop_after_moves_ == 0)
        emergency_stop_.store(true);
    if (report.outcome == InputOutcome::not_applied)
        gesture_running_.store(false);
    record({InputCall::Kind::Press, start, timestamp(), last_point_, report});
    return report;
}

InputReport SwipeRecorder::move(const SwipeSubmission& submission, ClientPoint point) noexcept {
    const auto start = timestamp();
    const auto report = input_.move(submission, point);
    if (report.outcome == InputOutcome::applied) {
        if (stop_after_moves_ == ++applied_moves_)
            emergency_stop_.store(true);
        last_point_ = point;
    }
    if (count_ < calls_.size() - 1)
        record({InputCall::Kind::Move, start, timestamp(), point, report});
    return report;
}

InputReport SwipeRecorder::release(const SwipeSubmission& submission) noexcept {
    const auto start = timestamp();
    const auto report = input_.release(submission);
    gesture_running_.store(false);
    record({InputCall::Kind::Release, start, timestamp(), last_point_, report});
    return report;
}

SwipeWait SwipeRecorder::wait_until(ClickMonotonicTime deadline_100ns, const std::atomic_bool& stop) noexcept {
    return input_.wait_until(deadline_100ns, stop);
}

const char* name(ProbeEnd end) {
    switch (end) {
    case ProbeEnd::EmergencyStop: return "EmergencyStop";
    case ProbeEnd::WorkflowPaused: return "WorkflowPaused";
    case ProbeEnd::TargetChanged: return "TargetChanged";
    }
    return "";
}

std::array<ClientPoint, 4> hover_points(std::int32_t client_width) {
    const auto scale = [client_width](std::int32_t value) {
        return static_cast<std::int32_t>((static_cast<std::int64_t>(value) * client_width + 960) / 1920);
    };
    auto points = kHoverReference;
    for (auto& point : points)
        point = {scale(point.x), scale(point.y)};
    return points;
}

ProbeEnd run_probe(const Window& window, ProbeMode mode, ClickInput& input, SwipeRecorder& swipe,
                   ActionRequest& request, const std::atomic_bool& emergency_stop,
                   ClickClock& clock, const ProbePorts& ports) {
    return Probe(window, mode, input, swipe, request, emergency_stop, clock, ports).run();
}

} // namespace stronghold
