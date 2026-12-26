#include "stronghold/swipe_probe.hpp"

#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/hud_swipes.hpp"
#include "stronghold/state_synthesis.hpp"
#include "test_support.hpp"

#include <initializer_list>

namespace stronghold {
namespace {
using test_support::expect;
using test_support::expect_error;
using namespace std::chrono_literals;

class FakeClock final : public ClickClock {
public:
    ClickMonotonicTime now = 100'000'000;
    bool fail = false;

    ClickMonotonicTime now_100ns() const override {
        if (fail)
            throw std::runtime_error("fake clock failure");
        return now;
    }
};

class FakeInput final : public ClickInput, public SwipeInput {
public:
    explicit FakeInput(FakeClock& clock, const std::atomic_bool& stop) : clock_(clock), stop_(stop) {}

    SwipeRecorder* recorder = nullptr;
    InputReport press_report{InputOutcome::applied, "fake_press"};
    InputReport move_report{InputOutcome::applied, "fake_move"};
    InputReport release_report{InputOutcome::applied, "fake_release"};
    const SwipeSubmission* last_submission = nullptr;
    ClickMonotonicTime press_by = 0;
    ClientPoint last_move;
    bool running_inside_press = false, running_inside_release = false;
    int unexpected_clicks = 0, presses = 0, releases = 0;
    std::size_t moves = 0, moves_after_stop = 0;

    Window inspect_target(const Window& expected) override { return expected; }
    InputReport press(const ClickSubmission&) noexcept override {
        ++unexpected_clicks;
        return {};
    }
    InputReport release(const ClickSubmission&) noexcept override {
        ++unexpected_clicks;
        return {};
    }
    ClickMonotonicTime step_100ns() const noexcept override { return 10 * k100nsPerMs; }
    InputReport press(const SwipeSubmission& submission) noexcept override {
        ++presses;
        last_submission = &submission;
        press_by = submission.press_by_100ns;
        running_inside_press = recorder->gesture_running();
        return press_report;
    }
    InputReport move(const SwipeSubmission& submission, ClientPoint point) noexcept override {
        ++moves;
        if (stop_.load())
            ++moves_after_stop;
        last_submission = &submission;
        last_move = point;
        return move_report;
    }
    InputReport release(const SwipeSubmission& submission) noexcept override {
        ++releases;
        last_submission = &submission;
        running_inside_release = recorder->gesture_running();
        return release_report;
    }
    SwipeWait wait_until(ClickMonotonicTime deadline, const std::atomic_bool& stop) noexcept override {
        if (stop.load())
            return SwipeWait::stopped;
        clock_.now = deadline;
        return SwipeWait::reached;
    }

private:
    FakeClock& clock_;
    const std::atomic_bool& stop_;
};

enum class Fault { None, Unknown, Overlay, MissingTime, Analyze, Load, Size, Pid, Capture, Throttled, Changed, Closed, Storage };

struct Shot {
    int center = 570;
    bool press = false;
    Fault fault = Fault::None;
    bool stop_during_analysis = false;
    int strip_change = 0;
    ClickMonotonicTime age = k100nsPerMs;
    ClickMonotonicTime press_age = 0;
    ClickMonotonicTime recognition_delay = 0;
};

class Session {
public:
    const Window window = test_support::fixture_window(1920, 1080);
    FakeClock clock;
    std::atomic_bool stop{false};
    FakeInput input{clock, stop};
    SwipeRecorder recorder;
    ActionRequest request;
    std::vector<ProbeEvent> events;
    std::vector<std::chrono::milliseconds> waits;
    std::vector<ClientPoint> hovers;
    std::function<void(const ProbeEvent&)> on_event;
    bool fail_first_hover = false;
    std::size_t saves = 0;

    Session(std::initializer_list<Shot> shots, std::optional<std::size_t> stop_after = {})
        : Session(std::vector<Shot>(shots), stop_after) {}

    explicit Session(std::vector<Shot> shots, std::optional<std::size_t> stop_after = {})
        : recorder(input, clock, stop, stop_after), shots_(std::move(shots)) {
        input.recorder = &recorder;
    }

    ProbeEnd run(ProbeMode mode = ProbeMode::Swipe) {
        const auto wait = [&](std::chrono::milliseconds delay) {
            waits.push_back(delay);
            clock.now += static_cast<ClickMonotonicTime>(delay.count()) * k100nsPerMs;
        };
        const ProbePorts ports{
            [&] { return capture(); },
            [&](const fs::path& path) {
                if (shot(path).fault == Fault::Load)
                    throw std::runtime_error("decode failed");
                return load(path);
            },
            [&](const fs::path& path) { return analyze(path); },
            [&](const Analysis& analysis) { return save(analysis); },
            [&](ClientPoint point) {
                hovers.push_back(point);
                if (fail_first_hover && hovers.size() == 1)
                    return InputReport{InputOutcome::not_applied, "fake_hover_failure"};
                return InputReport{InputOutcome::applied, "fake_hover"};
            },
            [&] { return std::optional{ScreenPoint{++cursor_reads_, 200}}; },
            wait,
            wait,
            [&](const ProbeEvent& event) {
                expect(event.json.find_first_of("\r\n") == std::string::npos && event.json.front() == '{' &&
                       event.json.back() == '}' && event.json.find("\"at_100ns\":\"") != std::string::npos,
                       "Every probe event must be one JSON object with a string timestamp.");
                events.push_back(event);
                if (on_event)
                    on_event(event);
            }
        };
        return run_probe(window, mode, input, recorder, request, stop, clock, ports);
    }

    std::vector<std::string> lines(std::string_view type) const {
        std::vector<std::string> result;
        for (const auto& event : events)
            if (event.type == type)
                result.push_back(event.json);
        return result;
    }

private:
    fs::path capture() {
        const auto index = times_.size();
        if (index >= shots_.size())
            throw std::logic_error("Probe attempted more captures than scripted");
        const auto& shot = shots_[index];
        clock.now += 500 * k100nsPerMs;
        times_.push_back(static_cast<std::int64_t>(clock.now - shot.age));
        if (shot.press)
            request.post(clock.now - shot.press_age);
        switch (shot.fault) {
        case Fault::Throttled: throw AdmissionError("capture_throttled", "fake admission", 70ms);
        case Fault::Capture: throw Error("capture_timeout", "fake\ncapture failure");
        case Fault::Changed: throw Error("window_changed", "fake window change");
        case Fault::Closed: throw Error("window_closed", "fake window close");
        case Fault::Storage: throw Error("archive_publish", "fake storage failure");
        default: break;
        }
        return fs::path(L"captures") / std::to_wstring(index);
    }

    const Shot& shot(const fs::path& path) const { return shots_.at(std::stoul(path.filename().wstring())); }

    LoadedCapture load(const fs::path& path) const {
        const auto index = std::stoul(path.filename().wstring());
        const auto& shot = shots_.at(index);
        auto capture = test_support::synthetic_covenant_capture(0, shot.strip_change, shot.center);
        capture.frame.source_time_100ns = shot.fault == Fault::MissingTime ? 0 : times_.at(index);
        if (shot.fault == Fault::Size)
            --capture.frame.width;
        if (shot.fault == Fault::Pid)
            ++capture.window.pid;
        return {std::to_string(index), path, std::move(capture), {}, {}};
    }

    Analysis analyze(const fs::path& path) {
        const auto& phase = shot(path);
        clock.now += phase.recognition_delay;
        if (phase.stop_during_analysis)
            stop.store(true);
        if (phase.fault == Fault::Analyze)
            throw Error("recognition_failed", "fake recognition failure");
        Analysis analysis;
        analysis.source = load(path);
        analysis.category = name(ScreenCategory::OrdinaryInGame);
        analysis.stage.status = "recognized";
        analysis.stage.value = name(Stage::Rest);
        analysis.round.status = "recognized";
        analysis.round.value = 5;
        analysis.covenant_bar = observe_covenant_bar(analysis.source.capture.frame);
        if (phase.fault == Fault::Unknown)
            analysis.category = name(ScreenCategory::Unknown);
        if (phase.fault == Fault::Overlay) {
            analysis.category = name(ScreenCategory::SpecialInGame);
            analysis.special_view = name(SpecialView::CovenantOverlay);
        }
        return analysis;
    }

    StateRecord save(const Analysis& analysis) {
        ++saves;
        StateRecord record;
        record.id = analysis.source.id;
        record.source = PackageFrameSource{"probe-test", {}, 1, analysis.source.capture.frame.source_time_100ns, {}};
        record.category = analysis.category;
        record.special_view = analysis.special_view;
        record.stage = analysis.stage;
        record.round = analysis.round;
        record.covenant_bar = analysis.covenant_bar;
        return record;
    }

    std::vector<Shot> shots_;
    std::vector<std::int64_t> times_;
    int cursor_reads_ = 0;
};

bool has(const std::string& text, std::string_view fragment) {
    return text.find(fragment) != std::string::npos;
}

void stopped(Session& session, ProbeEnd expected = ProbeEnd::EmergencyStop, ProbeMode mode = ProbeMode::Swipe) {
    expect(session.run(mode) == expected, "Probe returned the wrong end reason.");
    expect(session.lines("evidence").size() == 2 && session.events.back().type == "evidence",
           "Probe did not finish with two evidence events.");
    expect(session.input.moves_after_stop == 0 && session.input.unexpected_clicks == 0,
           "Probe sent unexpected input.");
}

void swipe_round_trip() {
    Session session({{}, {.press = true}, {}, {510, true}, {510, true}, {510, true}, {510},
                     {.stop_during_analysis = true}, {}, {}});
    stopped(session);
    const auto swipes = session.lines("swipe");
    const auto drops = session.lines("request_dropped");
    expect(swipes.size() == 2 && session.input.presses == 2 && session.input.releases == 2 &&
           has(swipes[0], "\"transition_id\":\"hud.covenants.to_end\"") &&
           has(swipes[1], "\"transition_id\":\"hud.covenants.to_start\""),
           "Two admitted presses must send the two directions in order.");
    expect(drops.size() == 2 && has(drops[0], "\"reason\":\"workflow_busy\"") &&
           has(drops[1], "\"reason\":\"frame_not_accepted\""),
           "F8 must be discarded both while waiting and on the confirming round.");
    const auto frames = session.lines("frame");
    expect(has(frames[3], "\"observe\":\"confirmed\"") && has(frames[0], "\"cursor_before\":{\"x\":1,\"y\":200}") &&
           has(frames[0], "\"cursor_after\":{\"x\":2,\"y\":200}"),
           "Frame events must contain confirmation and cursor evidence.");
    expect(has(swipes[0], "\"path\":{\"start\":{\"x\":1370,\"y\":132},\"end\":{\"x\":550,\"y\":132}}") &&
           has(swipes[0], "\"press_age_ms\":1.000000") && has(swipes[0], "\"calls\":[{\"kind\":\"Press\"") &&
           has(swipes[0], "\"finished_at_100ns\":\"") && has(swipes[0], "\"kind\":\"Release\""),
           "Swipe events must contain path and per-call evidence.");

    Session between({{540}, {540, true}, {540}, {.stop_during_analysis = true}, {}, {}});
    stopped(between);
    const auto between_swipes = between.lines("swipe");
    expect(between_swipes.size() == 1 && has(between_swipes[0], "\"transition_id\":\"hud.covenants.to_end\""),
           "The between position must select to_end first.");
}

void dropped_requests() {
    struct DropCase { Shot shot; const char* reason; std::size_t saved; };
    const DropCase cases[]{
        {{.press = true, .press_age = 3001 * k100nsPerMs}, "request_expired", 5},
        {{.press = true, .fault = Fault::Unknown}, "frame_not_accepted", 5},
        {{.press = true, .fault = Fault::MissingTime}, "frame_not_accepted", 4},
        {{.press = true, .fault = Fault::Analyze}, "frame_not_accepted", 4},
        {{.press = true, .fault = Fault::Capture}, "frame_not_accepted", 4},
    };
    for (const auto& item : cases) {
        Session session({{}, {}, item.shot, {}, {.stop_during_analysis = true}, {}, {}});
        stopped(session);
        const auto drops = session.lines("request_dropped");
        expect(session.input.presses == 0 && session.saves == item.saved && drops.size() == 1 &&
               has(drops[0], quote_json(item.reason)), "A dropped F8 must never reach the current or next gesture.");
    }
    Session no_swipe({{.press = true}, {}, {.stop_during_analysis = true}, {}, {}});
    stopped(no_swipe);
    const auto drops = no_swipe.lines("request_dropped");
    expect(no_swipe.input.presses == 0 && drops.size() == 1 && has(drops[0], "\"no_swipe_available\""),
           "The first frame does not have a synthesized swipe transition.");

    ActionRequest request;
    request.post(1);
    request.post(2);
    expect(request.take() == 2 && !request.take(), "The newest F8 must replace the previous one.");
}

void rejected_rechecks() {
    struct Case { Shot shot; const char* reason; };
    const Case cases[]{
        {{510}, "recheck_bar_changed"},
        {{.strip_change = 11}, "recheck_strip_changed"},
        {{.age = 801 * k100nsPerMs}, "recheck_stale"},
        {{.fault = Fault::Size}, "recheck_source_changed"},
        {{.fault = Fault::Pid}, "recheck_source_changed"},
        {{.fault = Fault::Capture}, "recheck_unavailable"},
        {{.fault = Fault::Load}, "recheck_unavailable"},
    };
    for (const auto& item : cases) {
        Session session({{}, {.press = true}, item.shot, {}, {.stop_during_analysis = true}, {}, {}});
        stopped(session);
        const auto drops = session.lines("request_dropped");
        expect(session.input.presses == 0 && drops.size() == 1 && has(drops[0], quote_json(item.reason)),
               "A failed recheck must consume the request without input.");
    }

    Session wrong_target({{}, {.press = true, .fault = Fault::Pid}, {.fault = Fault::Pid},
                          {.stop_during_analysis = true}, {}, {}});
    stopped(wrong_target);
    const auto source_drops = wrong_target.lines("request_dropped");
    expect(wrong_target.input.presses == 0 && source_drops.size() == 1 &&
           has(source_drops[0], "\"reason\":\"recheck_source_changed\""),
           "Matching capture identities must still match the probe target.");

    Session slow_log({{}, {.press = true}, {}, {.stop_during_analysis = true}, {}, {}});
    slow_log.on_event = [&](const ProbeEvent& event) {
        if (event.type == "recheck")
            slow_log.clock.now += 801 * k100nsPerMs;
    };
    stopped(slow_log);
    const auto drops = slow_log.lines("request_dropped");
    expect(slow_log.input.presses == 0 && drops.size() == 1 && has(drops[0], "recheck_stale"),
           "A recheck whose event stalls the loop may become stale before the press.");
}

void press_deadlines() {
    for (const auto mode : {ProbeMode::Swipe, ProbeMode::Hover}) {
        Session expired({{}, {.press = true, .press_age = 2900 * k100nsPerMs}, {},
                         {.stop_during_analysis = true}, {}, {}});
        stopped(expired, ProbeEnd::EmergencyStop, mode);
        const auto drops = expired.lines("request_dropped");
        expect(expired.input.presses == 0 && expired.hovers.empty() && drops.size() == 1 &&
               has(drops[0], "\"reason\":\"request_expired\""),
               "An F8 request that expired during a successful recheck must be dropped once.");
    }

    for (const auto press_age : {0 * k100nsPerMs, 2500 * k100nsPerMs}) {
        Session session({{}, {.press = true, .press_age = press_age}, {},
                         {.stop_during_analysis = true}, {}, {}});
        const auto start = session.clock.now;
        stopped(session);
        const auto expected = start + (press_age == 0 ? 2499 : 1500) * k100nsPerMs;
        expect(session.input.presses == 1 && session.input.press_by == expected,
               "The earlier of the frame and request deadlines must reach the press, including exactly 3000 ms.");
    }
}

void emergency_and_pause() {
    Session idle({{}, {}});
    idle.stop.store(true);
    stopped(idle);
    expect(idle.lines("frame").empty(), "Idle stop must proceed directly to evidence.");

    Session recognizing({{}, {.press = true, .stop_during_analysis = true}, {}, {}});
    stopped(recognizing);
    expect(recognizing.input.presses == 0, "Stopping during recognition must suppress the waiting F8.");

    Session pending({{}, {.press = true}, {}, {510, false, Fault::None, true}, {}, {}});
    stopped(pending);
    expect(pending.input.presses == 1 && pending.input.releases == 1, "Stop while pending must preserve one release.");

    Session after_recheck({{}, {.press = true}, {}, {}, {}});
    after_recheck.on_event = [&](const ProbeEvent& event) {
        if (event.type == "recheck")
            after_recheck.stop.store(true);
    };
    stopped(after_recheck);
    expect(after_recheck.input.presses == 0, "Stop after recheck must prevent the press.");

    for (const auto moves : {std::size_t{0}, std::size_t{3}}) {
        Session injected_stop({{}, {.press = true}, {}, {}, {}}, moves);
        stopped(injected_stop);
        expect(injected_stop.input.presses == 1 && injected_stop.input.moves == moves &&
               injected_stop.input.releases == 1, "Injected stop must release exactly once at the requested move count.");
    }

    for (const bool timeout : {true, false}) {
        const auto shot = timeout ? Shot{.fault = Fault::Unknown, .recognition_delay = kClickConfirmationTimeout100ns}
                                  : Shot{.fault = Fault::Overlay};
        Session paused({{}, {.press = true}, {}, shot, {.fault = Fault::Capture}, {.fault = Fault::Capture}});
        stopped(paused, ProbeEnd::WorkflowPaused);
        expect(has(paused.lines("frame").back(), timeout ? "\"pause_reason\":\"observation_timeout\"" :
                   "\"pause_reason\":\"unexpected_state\"") && has(paused.lines("evidence")[0], "\"error\":") &&
               has(paused.lines("evidence")[1], "\"error\":"),
               "A paused workflow must log the reason and return even when both evidence captures fail.");
    }
}

void capture_errors() {
    for (const auto fault : {Fault::Changed, Fault::Closed}) {
        Session session({Shot{.fault = fault}});
        expect(session.run() == ProbeEnd::TargetChanged && session.lines("capture_failed").size() == 1 &&
               session.lines("evidence").empty(), "Target change must end after the capture error.");
    }
    Session storage({Shot{.fault = Fault::Storage}});
    expect_error("archive_publish", [&] { storage.run(); });
    Session admission({{}, {}, {.press = true, .fault = Fault::Throttled}, {}, {}, {.stop_during_analysis = true}, {}, {}});
    stopped(admission);
    expect(admission.waits == std::vector{70ms} && admission.lines("capture_failed").empty() &&
           admission.lines("request_dropped").empty() && admission.input.presses == 1,
           "A throttled capture must wait and keep F8 for the frame that follows.");

    Session recheck({{}, {.press = true}, {.fault = Fault::Throttled}, {}, {.stop_during_analysis = true}, {}, {}});
    stopped(recheck);
    expect(recheck.waits == std::vector{70ms} && recheck.lines("capture_failed").empty() && recheck.input.presses == 1,
           "Pre-press capture must retry admission as part of the same request.");

    Session evidence({{.fault = Fault::Throttled}, {}, {}});
    evidence.stop.store(true);
    stopped(evidence);
    expect(evidence.waits == std::vector{70ms} && has(evidence.lines("evidence")[0], "\"capture\":"),
           "Evidence captures must accommodate capture admission with a bounded retry.");
}

void hover_sequence() {
    const auto points = hover_points(1920);
    std::vector<Shot> shots{{}};
    for (int i = 0; i < 6; ++i) {
        shots.push_back({.press = true});
        shots.push_back({});
    }
    shots.insert(shots.end(), {{.stop_during_analysis = true}, {}, {}});
    Session session(std::move(shots));
    session.fail_first_hover = true;
    stopped(session, ProbeEnd::EmergencyStop, ProbeMode::Hover);
    expect(session.hovers == std::vector{points[0], points[0], points[1], points[2], points[3], points[0]} &&
           session.input.presses == 0 && session.input.releases == 0, "Hover must wrap and retry the same point after failure.");
    const auto hovers = session.lines("hover");
    expect(hovers.size() == 6 && has(hovers[1], "\"index\":1") &&
           has(hovers[1], "\"reference\":{\"x\":1370,\"y\":132}") &&
           has(hovers[1], "\"point\":{\"x\":1370,\"y\":132}") &&
           has(hovers[1], "\"screen_point\":{\"x\":1365,\"y\":152}"),
           "Hover events must log the index and all three coordinate spaces.");
    for (const int width : {1920, 2560, 1440}) {
        const auto scaled = hover_points(width);
        const auto swipes = hud_covenant_swipes("in_game.rest", width, width * 9 / 16, CovenantBarAlignment::Between);
        expect(swipes.size() == 2 && scaled[0] == swipes[0].path.start && scaled[1] == swipes[0].path.end,
               "First and second hover points must be the scaled gesture endpoints.");
        const auto region = swipes[0].safe_region;
        for (const auto point : scaled)
            expect(point.x >= region.left && point.x < region.right && point.y >= region.top && point.y < region.bottom,
                   "A hover point is outside the safe region.");
    }
}

void recorder_rules() {
    FakeClock clock;
    std::atomic_bool stop{false};
    FakeInput input(clock, stop);
    SwipeRecorder recorder(input, clock, stop, {});
    input.recorder = &recorder;
    const auto window = test_support::fixture_window(1920, 1080);
    const auto swipes = hud_covenant_swipes("in_game.rest", 1920, 1080, CovenantBarAlignment::LeftAligned);
    const SwipeSubmission submission{window, "test", swipes.front(), recorder.step_100ns()};
    for (const auto outcome : {InputOutcome::not_applied, InputOutcome::unknown, InputOutcome::applied}) {
        recorder.clear();
        input.press_report = {outcome, "fake_press"};
        const auto press = recorder.press(submission);
        expect(press.outcome == outcome && press.code == "fake_press" && input.running_inside_press &&
               input.last_submission == &submission && recorder.gesture_running() == (outcome != InputOutcome::not_applied),
               "Recorder changed the press report, submission, or running state.");
        if (outcome != InputOutcome::not_applied) {
            const auto release = recorder.release(submission);
            expect(release.outcome == input.release_report.outcome && release.code == input.release_report.code &&
                   input.running_inside_release && !recorder.gesture_running(),
                   "Recorder must retain running until the inner release returns.");
        }
    }
    recorder.clear();
    clock.fail = true;
    recorder.press(submission);
    const ClientPoint point{123, 456};
    for (std::size_t i = 0; i < kSwipeMaxMoves + 3; ++i) {
        const auto move = recorder.move(submission, point);
        if (i == 0)
            expect(move.outcome == InputOutcome::applied && move.code == "fake_move" && input.last_move == point &&
                   input.last_submission == &submission, "Recorder changed the move report or arguments.");
    }
    recorder.release(submission);
    const auto calls = recorder.calls();
    expect(calls.size() == kSwipeMaxMoves + 2 && calls.front().point == submission.transition.path.start &&
           calls[1].point == point && calls[1].started_at == 0 && calls[1].finished_at == 0 &&
           calls.back().kind == InputCall::Kind::Release && calls.back().point == point,
           "Recorder must bound its calls, retain release and use zero when the clock throws.");
}

void options_table() {
    const auto root = fs::current_path();
    const auto output = (root / L"probe output").wstring(), maa = (root / L"missing model root").wstring();
    const std::vector<std::wstring> swipe{L"--output", output, L"--mode", L"swipe", L"--maa-root", maa};
    const auto parsed = parse_probe_options(swipe);
    expect(parsed.mode == ProbeMode::Swipe && parsed.output == fs::path(output) && parsed.maa_root == fs::path(maa) &&
           !parsed.stop_after_moves, "Parser did not retain the absolute paths and swipe mode.");
    auto hover = swipe;
    hover[3] = L"hover";
    expect(parse_probe_options(hover).mode == ProbeMode::Hover, "Parser did not accept hover.");
    for (const auto& value : {L"0", L"0003", L"250"}) {
        auto args = swipe;
        args.insert(args.end(), {L"--stop-after-moves", value});
        expect(parse_probe_options(args).stop_after_moves == std::stoul(value), "Valid decimal count was refused.");
    }
    const std::vector<std::vector<std::wstring>> suffixes{
        {L"--unknown", L"1"}, {L"--mode", L"swipe"}, {L"--output", output}, {L"--maa-root", maa},
        {L"--stop-after-moves"}, {L"--stop-after-moves", L""}, {L"--stop-after-moves", L"+1"},
        {L"--stop-after-moves", L"-1"}, {L"--stop-after-moves", L" 1"}, {L"--stop-after-moves", L"1a"},
        {L"--stop-after-moves", L"251"}, {L"--stop-after-moves", L"18446744073709551616"},
        {L"--stop-after-moves", L"0", L"--stop-after-moves", L"1"},
    };
    for (const auto& suffix : suffixes) {
        auto args = swipe;
        args.insert(args.end(), suffix.begin(), suffix.end());
        expect_error("invalid_argument", [&] { parse_probe_options(args); });
    }
    for (std::size_t value_index : {1, 3, 5}) {
        auto args = swipe;
        args[value_index] = L"relative";
        expect_error("invalid_argument", [&] { parse_probe_options(args); });
        args.erase(args.begin() + static_cast<std::ptrdiff_t>(value_index - 1),
                   args.begin() + static_cast<std::ptrdiff_t>(value_index + 1));
        expect_error("invalid_argument", [&] { parse_probe_options(args); });
    }
    hover.insert(hover.end(), {L"--stop-after-moves", L"0"});
    expect_error("invalid_argument", [&] { parse_probe_options(hover); });
}

} // namespace

void run_swipe_probe_tests() {
    options_table();
    recorder_rules();
    swipe_round_trip();
    dropped_requests();
    rejected_rechecks();
    press_deadlines();
    emergency_and_pause();
    capture_errors();
    hover_sequence();
}

} // namespace stronghold
