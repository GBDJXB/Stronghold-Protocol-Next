#include "stronghold/live_observation.hpp"
#include "test_support.hpp"

#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace stronghold {
namespace {
using namespace std::chrono_literals;
using test_support::expect;
using test_support::expect_error;

constexpr std::int64_t second = 10'000'000;

template <class Event> std::vector<Event> only(const std::vector<ObserveEvent>& events) {
    std::vector<Event> result;
    for (const auto& event : events)
        if (const auto* value = std::get_if<Event>(&event)) result.push_back(*value);
    return result;
}

StateRecord record_of(const Analysis& analysis) {
    StateRecord record;
    record.id = "record-" + analysis.source.id;
    record.source = WgcRecordSource{analysis.source.id, {}, {}, analysis.source.directory};
    record.source_metadata_json = "{\"source_frame\":{\"clock\":\"qpc\",\"unit\":\"100ns\",\"time\":\"" +
        std::to_string(analysis.source.capture.frame.source_time_100ns) + "\"}}";
    record.category = analysis.category;
    record.reason = analysis.reason;
    record.round = analysis.round;
    return record;
}

// Runs observe on scripted captures and a clock that advances only when the capture thread waits.
// The script holds one action for each capture; the run stops once it has ended and settled() holds.
class Scenario {
public:
    using Action = std::function<void()>;
    ObservePolicy policy;
    ObservePorts ports;
    std::vector<Action> script;
    std::function<bool()> settled = [] { return true; };
    Window window = test_support::fixture_window();
    std::map<int, std::int64_t> source_times;  // default: frame n is taken at n seconds
    std::vector<ObserveEvent> events;
    std::vector<std::chrono::milliseconds> waits;
    std::vector<fs::path> analyzed;
    std::vector<fs::path> saved;

    Scenario() {
        // The scripted captures do not wait for recognition, so only the overflow test keeps the small queue.
        policy.queue_capacity = 100;
        ports.now = [this] { return time_; };
        ports.source_clock = [] { return 1000 * second; };
        ports.wait_until = [this](auto time, std::stop_token) {
            waits.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(time - time_));
            time_ = time;
        };
        ports.select = [this] { return window; };
        ports.capture = [this](const Window&, const fs::path& output) {
            if (captures_ == script.size()) {
                wait([this] { return settled(); });
                stop.request_stop();
                throw Error("window_closed", "The script has ended.");
            }
            const auto& action = script[captures_++];
            if (action) action();
            const auto id = std::to_string(captures_);
            return SavedCapture{id, output / id};
        };
        ports.analyze = [this](const fs::path& capture) {
            change([&] { analyzed.push_back(capture); });
            if (on_analyze) on_analyze(std::stoi(capture.filename().wstring()));
            return analysis(capture);
        };
        ports.save = [this](const Analysis& value, const fs::path& output) {
            change([&] { saved.push_back(output); });
            return record_of(value);
        };
        ports.emit = [this](const ObserveEvent& event) { change([&] { events.push_back(event); }); };
    }

    std::function<void(int)> on_analyze;
    std::stop_source stop;

    Analysis analysis(const fs::path& capture) const {
        const auto number = std::stoi(capture.filename().wstring());
        Analysis result;
        result.source.id = std::to_string(number);
        result.source.directory = capture;
        const auto time = source_times.find(number);
        result.source.capture.frame.source_time_100ns = time == source_times.end() ? number * second : time->second;
        result.category = "ordinary_in_game";
        result.reason = "stable_rest_text_anchors";
        result.round.status = "recognized";
        result.round.value = 3;
        return result;
    }

    // Waits for the other thread. A missing step fails the test instead of hanging it.
    void wait(const std::function<bool()>& ready) {
        std::unique_lock lock(mutex_);
        const auto deadline = std::chrono::steady_clock::now() + 20s;
        // A stop does not notify, so look again after a short time.
        while (!changed_.wait_for(lock, 5ms, ready)) {
            if (std::chrono::steady_clock::now() < deadline) continue;
            stop.request_stop();
            throw std::runtime_error("The observation scenario did not progress.");
        }
    }
    std::size_t count_observed() const { return only<FrameObserved>(events).size(); }
    void run() { observe(L"C:\\observations", policy, ports, stop.get_token()); }

private:
    template <class Change> void change(Change action) {
        {
            const std::lock_guard lock(mutex_);
            action();
        }
        changed_.notify_all();
    }

    std::size_t captures_ = 0;
    std::chrono::steady_clock::time_point time_{};
    std::mutex mutex_;
    std::condition_variable changed_;
};

Scenario::Action fail_with(const char* code) {
    return [code] { throw Error(code, "Scripted failure."); };
}

void queue_rules() {
    PendingFrames queue(3);
    expect(!queue.pop() && queue.empty(), "An empty queue must have no frame.");
    for (const auto* name : {L"1", L"2", L"3"}) expect(queue.push({L"s", name}) == 0, "A queue with room dropped frames.");
    expect(queue.pop()->capture == L"1", "The oldest frame must leave first.");
    expect(queue.push({L"s", L"4"}) == 0, "A freed place must be usable.");
    expect(queue.push({L"s", L"5"}) == 3, "A full queue must report every dropped frame.");
    expect(queue.pop()->capture == L"5" && queue.empty(), "Only the new frame may stay after an overflow.");
    expect_error("invalid_argument", [] { PendingFrames none(0); });
}

void frames_reach_the_state() {
    Scenario run;
    run.script.resize(3);
    run.settled = [&] { return run.count_observed() == 3; };
    run.run();
    const auto frames = only<FrameObserved>(run.events);
    expect(run.events.size() == 3 && !frames[0].state.round.value && frames[1].state.round.value == 3,
           "Frames must pass through the synthesis in order.");
    expect(frames[2].state.as_of.qpc_100ns == 3 * second && frames[2].age_ms == 997'000.0,
           "A frame must report its source time and its age.");
    expect(frames[0].session.parent_path() == L"C:\\observations" &&
           frames[0].capture == frames[0].session / L"captures" / L"1" && run.saved[0] == frames[0].session / L"states" &&
           frames[2].session == frames[0].session, "One game process must use one session directory.");
    expect(run.waits.front() == 1000ms, "Captures must start one interval apart.");
}

void slow_recognition_drops_queued_frames() {
    Scenario run;
    run.policy.queue_capacity = ObservePolicy{}.queue_capacity;
    run.script.resize(5);
    run.script[1] = [&] { run.wait([&] { return run.analyzed.size() == 1; }); };
    run.on_analyze = [&](int number) {
        if (number == 1) run.wait([&] { return !only<FramesDropped>(run.events).empty(); });
    };
    run.settled = [&] { return run.count_observed() == 2; };
    run.run();
    const auto dropped = only<FramesDropped>(run.events);
    expect(dropped.size() == 1 && dropped[0].count == 3 && dropped[0].reason == DropReason::QueueFull,
           "An overflow must report the three dropped frames.");
    expect(run.analyzed.size() == 2 && run.analyzed[1].filename() == L"5",
           "The running frame must finish and the newest frame must follow.");
}

void capture_failures_and_recovery() {
    Scenario run;
    run.script = {fail_with("window_minimized"), fail_with("window_minimized"), {}, fail_with("no_window"),
                  fail_with("no_window"), fail_with("window_occluded"), fail_with("no_window"), {}, {}};
    run.settled = [&] { return run.count_observed() == 3; };
    run.run();
    const auto unavailable = only<CaptureUnavailable>(run.events);
    expect(unavailable.size() == 1 && unavailable[0].failures == 3 && unavailable[0].code == "window_occluded",
           "Three failures in a row must be reported once, with the latest cause.");
    expect(only<CaptureRecovered>(run.events).size() == 1, "The first capture after an outage must report recovery once.");
    const auto frames = only<FrameObserved>(run.events);
    expect(frames.back().session == frames.front().session && frames.back().state.round.value == 3,
           "The same game must keep its session and state across an outage.");
}

void admission_errors_are_not_failures() {
    Scenario run;
    const Scenario::Action busy = [] { throw AdmissionError("capture_throttled", "Scripted.", 120ms); };
    run.script = {busy, busy, busy, busy, {}};
    run.settled = [&] { return run.count_observed() == 1; };
    run.run();
    expect(run.events.size() == 1 && run.waits.size() >= 5 && run.waits[0] == 120ms && run.waits[3] == 120ms,
           "A throttled capture must wait as told and must not count as a failure.");
}

void restarted_game_starts_a_session() {
    Scenario run;
    // A moved window belongs to the same game.
    run.script = {{}, [&] { run.window.left += 10; }, [&] { run.window.pid += 1; }, {}};
    run.settled = [&] { return run.count_observed() == 4; };
    // The window changes after the third selection, so the fourth capture is the first of the new game.
    run.run();
    const auto frames = only<FrameObserved>(run.events);
    expect(frames[2].session == frames[0].session && frames[2].state.round.value == 3,
           "A moved window must not start a session.");
    expect(frames[3].session != frames[0].session && !frames[3].state.round.value && frames[3].state.round.candidate == 3,
           "A new game process must start a session with an empty state.");
}

void unusable_frames_are_skipped() {
    Scenario run;
    run.script.resize(6);
    run.source_times = {{3, 2 * second}, {4, 0}};
    run.on_analyze = [&](int number) {
        if (number == 2) throw Error("archive_image_invalid", "Scripted failure.");
        if (number == 5) throw std::runtime_error("\xff");
    };
    run.source_times[1] = 2 * second;
    run.settled = [&] { return run.events.size() == 6; };
    run.run();
    const auto failed = only<FrameFailed>(run.events);
    expect(failed.size() == 3 && failed[0].code == "archive_image_invalid" && failed[1].code == "source_time_unavailable" &&
           failed[2].code == "internal_error", "A frame that fails must be reported and skipped.");
    const auto dropped = only<FramesDropped>(run.events);
    expect(dropped.size() == 1 && dropped[0].count == 1 && dropped[0].reason == DropReason::SourceTimeNotIncreasing,
           "A frame that is not newer must be dropped.");
    const auto frames = only<FrameObserved>(run.events);
    expect(run.saved.size() == 2 && frames.size() == 2 && frames[1].state.notes.empty() &&
           frames[1].state.round.value == 3, "Skipped frames must leave no record and must not change the state.");
    for (const auto& event : run.events) (void)wide(observe_event_json(event));
}

void storage_failures_end_the_observation() {
    for (const auto* code : {"archive_directory", "png_encoder", "storage_failed"}) {
        Scenario run;
        run.script = {{}, [code] {
            // The capture layer wraps errors from the worker.
            throw CaptureError(Error(code, "Scripted failure."), {});
        }};
        expect_error(code, [&] { run.run(); });
        expect(only<CaptureUnavailable>(run.events).empty(), "A storage failure was reported as a capture failure.");
    }
    Scenario run;
    run.script.resize(1);
    run.settled = [&] { return run.stop.stop_requested(); };
    run.ports.save = [&](const Analysis&, const fs::path&) -> StateRecord {
        run.stop.request_stop();
        throw Error("state_io", "Scripted failure.");
    };
    expect_error("state_io", [&] { run.run(); });
    expect(run.events.empty(), "A frame without a record must not be reported.");
}

void stop_finishes_the_running_frame() {
    Scenario run;
    run.script.resize(3);
    run.on_analyze = [&](int number) {
        if (number == 1) run.wait([&] { return run.stop.stop_requested(); });
    };
    run.script[1] = [&] { run.wait([&] { return run.analyzed.size() == 1; }); };
    run.run();
    expect(run.analyzed.size() == 1 && run.count_observed() == 1,
           "A stop must finish the running frame and leave the queued frames.");

    // A stop must also end the wait between two captures.
    std::stop_source stop;
    std::jthread stopping([&] { stop.request_stop(); });
    const auto started = std::chrono::steady_clock::now();
    wait_until_or_stop(started + 60s, stop.get_token());
    expect(std::chrono::steady_clock::now() - started < 30s, "A stop did not end the wait.");
}

// Saves real records, then replays the session directory as replay-states does.
void live_output_matches_replay() {
    struct Directory {
        fs::path path = fs::temp_directory_path() / wide("stronghold-observe-" + unique_id());
        ~Directory() { std::error_code ec; fs::remove_all(path, ec); }
    } directory;
    Scenario run;
    run.script.resize(12);
    run.source_times = {{7, 5 * second}};
    run.ports.capture = [&run, scripted = run.ports.capture](const Window& window, const fs::path& output) {
        const auto numbered = scripted(window, output);
        auto frame = Frame{window.width, window.height, std::vector<std::uint8_t>(pixel_bytes(window.width, window.height), 90)};
        frame.source_time_100ns = run.analysis(numbered.directory).source.capture.frame.source_time_100ns;
        Capture capture;
        capture.window = window;
        capture.frame = std::move(frame);
        capture.method = "wgc";
        capture.requested_at = capture.completed_at = utc_now();
        return save_capture(capture, output);
    };
    run.ports.analyze = [](const fs::path& path) {
        Analysis result;
        result.source = load_capture_archive(path);
        const auto number = static_cast<int>(result.source.capture.frame.source_time_100ns / second);
        result.category = "ordinary_in_game";
        result.reason = "stable_rest_text_anchors";
        result.round.status = result.funds.status = "recognized";
        result.round.value = number < 6 ? 3 : number == 9 ? 2 : 4;
        result.round.confidence = result.funds.confidence = .99;
        result.round.raw_text = std::to_string(*result.round.value);
        result.funds.value = number;
        result.funds.raw_text = std::to_string(number);
        result.runtime_version = "test";
        result.round.model_sha256 = result.funds.model_sha256 = result.model_sha256 = std::string(64, 'a');
        result.round.dictionary_sha256 = result.funds.dictionary_sha256 = result.dictionary_sha256 = std::string(64, 'b');
        return result;
    };
    run.ports.save = [](const Analysis& analysis, const fs::path& output) {
        return load_state_record(save_state_record(analysis, output));
    };
    run.settled = [&] { return run.events.size() == 12; };
    observe(directory.path, run.policy, run.ports, run.stop.get_token());

    const auto live = only<FrameObserved>(run.events);
    expect(live.size() == 11 && only<FramesDropped>(run.events).size() == 1, "The late frame must be the only one missing.");
    const auto records = load_session_records(live.front().session / L"states");
    expect(records.frames.size() == live.size() && records.skipped == 0, "Every reported frame must have a record.");
    SynthesisState state;
    bool noted = false;
    for (std::size_t i = 0; i < live.size(); ++i) {
        const auto first_note = state.notes.size();
        state = step(std::move(state), records.frames[i], run.policy.synthesis);
        const auto fields = synthesis_fields_json(records.frames[i], state, first_note);
        expect(observe_event_json(live[i]).ends_with("," + fields + "}"), "Live and replayed states differ.");
        noted = noted || state.notes.size() > first_note;
    }
    expect(noted && state.round.value == 4, "The comparison must cover a round change and a note.");
}
}

void run_live_observation_tests() {
    queue_rules();
    frames_reach_the_state();
    slow_recognition_drops_queued_frames();
    capture_failures_and_recovery();
    admission_errors_are_not_failures();
    restarted_game_starts_a_session();
    unusable_frames_are_skipped();
    storage_failures_end_the_observation();
    stop_finishes_the_running_frame();
    live_output_matches_replay();
}
}
