#include "internal.hpp"
#include "stronghold/swipe_probe.hpp"

#include <Windows.h>

#include <algorithm>
#include <exception>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <thread>

namespace {
using namespace stronghold;
using namespace std::chrono_literals;

std::atomic_bool emergency_stop{false};
std::atomic<const SwipeRecorder*> active_recorder{nullptr};
std::atomic_uint console_readers{0};
std::atomic_uint ignored_presses{0};

BOOL WINAPI stop_probe(DWORD) {
    emergency_stop.store(true);
    ++console_readers;
    if (const auto* recorder = active_recorder.load()) {
        const auto start = GetTickCount64();
        while (recorder->gesture_running() && GetTickCount64() - start < 1000)
            Sleep(5);
    }
    --console_readers;
    return TRUE;
}

class ConsoleHandler {
public:
    ConsoleHandler() {
        if (!SetConsoleCtrlHandler(nullptr, FALSE) || !SetConsoleCtrlHandler(stop_probe, TRUE))
            throw Error("console_handler", "Cannot install console stop handler: " + std::to_string(GetLastError()));
        // Selecting text with the mouse would block every write to the console, and the loop with it.
        const auto input = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode = 0;
        if (GetConsoleMode(input, &mode))
            SetConsoleMode(input, (mode | ENABLE_EXTENDED_FLAGS) & ~static_cast<DWORD>(ENABLE_QUICK_EDIT_MODE));
    }
    ~ConsoleHandler() { SetConsoleCtrlHandler(stop_probe, FALSE); }

    ConsoleHandler(const ConsoleHandler&) = delete;
    ConsoleHandler& operator=(const ConsoleHandler&) = delete;
};

class PublishedRecorder {
public:
    explicit PublishedRecorder(const SwipeRecorder& recorder) { active_recorder.store(&recorder); }
    ~PublishedRecorder() {
        active_recorder.store(nullptr);
        // A handler that read the old pointer must leave before the recorder is destroyed.
        while (console_readers.load() != 0)
            Sleep(5);
    }

    PublishedRecorder(const PublishedRecorder&) = delete;
    PublishedRecorder& operator=(const PublishedRecorder&) = delete;
};

class Hotkeys {
public:
    Hotkeys(ActionRequest& request, const std::atomic<std::uint64_t>& target) {
        std::promise<void> ready;
        auto result = ready.get_future();
        thread_ = std::thread([this, &request, &target, ready = std::move(ready)]() mutable {
            listen(request, target, ready);
        });
        try {
            result.get();
        } catch (...) {
            thread_.join();
            throw;
        }
    }

    ~Hotkeys() {
        while (!PostThreadMessageW(thread_id_, WM_QUIT, quit_token(), 0) &&
               GetLastError() == ERROR_NOT_ENOUGH_QUOTA)
            Sleep(1);
        thread_.join();
    }

private:
    static constexpr int kActionId = 1, kStopId = 2;

    WPARAM quit_token() const { return reinterpret_cast<WPARAM>(this); }

    void listen(ActionRequest& request, const std::atomic<std::uint64_t>& target, std::promise<void>& ready) {
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        thread_id_ = GetCurrentThreadId();
        bool action_registered = false, stop_registered = false, initialized = false;
        try {
            action_registered = RegisterHotKey(nullptr, kActionId, MOD_NOREPEAT, VK_F8) != FALSE;
            if (!action_registered)
                throw Error("hotkey_unavailable", "Cannot register F8: " + std::to_string(GetLastError()));
            stop_registered = RegisterHotKey(nullptr, kStopId, MOD_NOREPEAT, VK_F9) != FALSE;
            if (!stop_registered)
                throw Error("hotkey_unavailable", "Cannot register F9: " + std::to_string(GetLastError()));
            if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST))
                throw Error("hotkey_unavailable", "Cannot set priority for F8 and F9: " + std::to_string(GetLastError()));
            ready.set_value();
            initialized = true;

            BOOL status;
            while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
                if (message.message != WM_HOTKEY)
                    continue;
                if (message.wParam == kStopId) {
                    emergency_stop.store(true);
                } else if (message.wParam == kActionId && !emergency_stop.load()) {
                    const auto hwnd = target.load();
                    if (hwnd != 0 && reinterpret_cast<std::uintptr_t>(GetForegroundWindow()) == hwnd) {
                        request.post(static_cast<ClickMonotonicTime>(monotonic_100ns()));
                    } else {
                        // A console write can block, and this thread also has to receive F9.
                        ++ignored_presses;
                    }
                }
            }
            if (status == -1 || message.wParam != quit_token())
                emergency_stop.store(true);
        } catch (...) {
            emergency_stop.store(true);
            if (!initialized)
                ready.set_exception(std::current_exception());
        }
        if (stop_registered)
            UnregisterHotKey(nullptr, kStopId);
        if (action_registered)
            UnregisterHotKey(nullptr, kActionId);
    }

    std::thread thread_;
    DWORD thread_id_ = 0;
};

std::string event_json(std::string_view type, const std::string& fields) {
    return "{\"type\":" + quote_json(std::string(type)) +
           ",\"at_100ns\":" + quote_json(std::to_string(monotonic_100ns())) + fields + "}";
}

std::string started_fields(const ProbeOptions& options, const Window& window,
                           const NeuralTextRecognizer& general, const NeuralTextRecognizer& characters) {
    const auto points = hover_points(window.width);
    std::string point_list;
    for (const auto& point : points) {
        if (!point_list.empty())
            point_list += ',';
        point_list += "{\"x\":" + std::to_string(point.x) + ",\"y\":" + std::to_string(point.y) + "}";
    }
    return ",\"mode\":" + quote_json(options.mode == ProbeMode::Hover ? "hover" : "swipe") +
        ",\"stop_after_moves\":" + (options.stop_after_moves ? std::to_string(*options.stop_after_moves) : "null") +
        ",\"window\":{\"hwnd\":" + quote_json(std::to_string(window.hwnd)) + ",\"pid\":" + std::to_string(window.pid) +
        ",\"client_rect\":{\"left\":" + std::to_string(window.left) + ",\"top\":" + std::to_string(window.top) +
        ",\"width\":" + std::to_string(window.width) + ",\"height\":" + std::to_string(window.height) + "}}" +
        ",\"recognizer_version\":" + quote_json(Analysis{}.recognizer_version) +
        ",\"runtime_version\":" + quote_json(general.runtime_version) +
        ",\"general_model_sha256\":" + quote_json(general.model_sha256) +
        ",\"characters_model_sha256\":" + quote_json(characters.model_sha256) +
        ",\"hover_points\":[" + point_list + "]";
}

// An overlapping window is often a notification that goes away by itself.
Window wait_for_window() {
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    for (;;) {
        const auto window = select_window({});
        if (!window.identity_verified)
            throw Error("window_identity_unverified", "The probe requires a verified game process identity.");
        try {
            require_usable(window);
            return window;
        } catch (const Error& error) {
            if (error.code != "window_occluded" || emergency_stop.load() || std::chrono::steady_clock::now() >= deadline)
                throw;
        }
        std::this_thread::sleep_for(200ms);
    }
}

using Emit = std::function<void(const ProbeEvent&)>;

void run_logged(const ProbeOptions& options, const fs::path& capture_worker, OcrModels& models, const Emit& emit,
                bool& button_may_be_down) {
    const auto emit_event = [&](std::string_view type, const std::string& fields) {
        emit({type, event_json(type, fields)});
    };
    const auto& general = models.general();
    const auto& characters = models.characters();
    const ConsoleHandler console;
    auto mouse = make_win32_mouse_os();
    MonotonicClickClock clock;
    SendInputAdapter adapter(*mouse, clock, emergency_stop);
    SwipeRecorder recorder(adapter, clock, emergency_stop, options.stop_after_moves);
    const PublishedRecorder published(recorder);
    ActionRequest request;
    std::atomic<std::uint64_t> target{0};
    const Hotkeys hotkeys(request, target);
    const auto window = wait_for_window();
    target.store(window.hwnd);

    const ProbePorts ports{
        [&] {
            if (const auto count = ignored_presses.exchange(0))
                emit_event("request_ignored", ",\"reason\":\"game_not_foreground\",\"count\":" + std::to_string(count));
            return capture_and_save(window, options.output / L"captures", capture_worker).directory;
        },
        load_capture_archive,
        [&](const fs::path& path) { return analyze_capture_archive(path, models); },
        [&](const Analysis& analysis) { return load_state_record(save_state_record(analysis, options.output / L"states")); },
        [&](ClientPoint point) { return adapter.hover(window, point); },
        [&] { return mouse->cursor_position(); },
        [](std::chrono::milliseconds duration) {
            const auto deadline = std::chrono::steady_clock::now() + duration;
            while (!emergency_stop.load()) {
                const auto now = std::chrono::steady_clock::now();
                if (now >= deadline)
                    break;
                std::this_thread::sleep_until(std::min(deadline, now + 10ms));
            }
        },
        [](std::chrono::milliseconds duration) { std::this_thread::sleep_for(duration); },
        emit
    };

    button_may_be_down = true;
    emit_event("started", started_fields(options, window, general, characters));
    std::exception_ptr failure;
    const char* end_name = "error";
    try {
        end_name = name(run_probe(window, options.mode, adapter, recorder, request, emergency_stop, clock, ports));
    } catch (...) {
        failure = std::current_exception();
    }

    std::optional<bool> down;
    try {
        down = mouse->left_button_down();
        button_may_be_down = *down;
        if (*down)
            std::cerr << "The left button is still down. Click the left button once by hand.\n";
    } catch (...) {
        if (!failure)
            failure = std::current_exception();
    }
    try {
        emit_event("finished", ",\"end\":" + quote_json(failure ? "error" : end_name) +
                   ",\"left_button_down\":" + (down ? (*down ? "true" : "false") : "null"));
    } catch (...) {
        if (!failure)
            throw;
    }
    if (failure)
        std::rethrow_exception(failure);
}

// hold_console is cleared when probe.jsonl says how the session ended and nothing is left for the user to do.
void run_session(const ProbeOptions& options, bool& hold_console) {
    std::error_code output_error;
    if (fs::exists(fs::symlink_status(options.output, output_error)))
        throw Error("output_exists", "The probe output directory already exists.");
    if (output_error && output_error != std::errc::no_such_file_or_directory)
        throw Error("output_failed", "Cannot inspect the probe output path: " + std::to_string(output_error.value()));
    const auto capture_worker = executable_path().parent_path() / L"stronghold-capture.exe";
    if (!fs::is_regular_file(capture_worker))
        throw Error("capture_worker_missing", "stronghold-capture.exe must be beside stronghold-probe.exe.");
    OcrModels models(options.maa_root, 4);
    // Models load on first use. Load them now so that a wrong path leaves no output directory behind.
    models.general();
    models.characters();
    if (!fs::create_directories(options.output, output_error)) {
        std::error_code status_error;
        if (!output_error || fs::exists(fs::symlink_status(options.output, status_error)))
            throw Error("output_exists", "The probe output directory already exists.");
        throw Error("output_failed", "Cannot create the probe output directory: " + std::to_string(output_error.value()));
    }
    std::ofstream log(options.output / L"probe.jsonl", std::ios::binary);
    if (!log)
        throw Error("output_failed", "Cannot open probe.jsonl.");

    const Emit emit = [&](const ProbeEvent& event) {
        log << event.json << '\n' << std::flush;
        if (!log)
            throw Error("output_failed", "Cannot write probe.jsonl.");
        if (event.type != "frame") {
            std::cout << event.json << '\n' << std::flush;
            if (!std::cout)
                throw Error("output_failed", "Cannot write to standard output.");
        }
    };
    bool button_may_be_down = false;
    const auto record_failure = [&](const Error& error) {
        emit({"failed", event_json("failed", ",\"error\":{\"code\":" + quote_json(error.code) +
                                   ",\"message\":" + quote_json(error.what()) + "}")});
        hold_console = button_may_be_down;
    };
    try {
        run_logged(options, capture_worker, models, emit, button_may_be_down);
        hold_console = button_may_be_down;
    } catch (const Error& error) {
        record_failure(error);
        throw;
    } catch (const std::exception&) {
        record_failure(Error("internal_error", "Unexpected local system failure."));
        throw;
    }
}

void show_error(const Error& error) {
    std::cout << "{\"ok\":false,\"error\":{\"code\":" << quote_json(error.code) <<
        ",\"message\":" << quote_json(error.what()) << "}}\n" << std::flush;
}

void wait_for_console_enter() {
    DWORD process = 0;
    DWORD mode = 0;
    if (GetConsoleProcessList(&process, 1) == 1 && process == GetCurrentProcessId() &&
        GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)) {
        std::cerr << "Press Enter to close.\n";
        std::string line;
        std::getline(std::cin, line);
    }
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    bool hold_console = true;
    try {
        if (argc == 1 || (argc == 2 && std::wstring_view(argv[1]) == L"--help")) {
            std::cout << "stronghold-probe.exe --mode hover|swipe --output <absolute new directory> "
                         "--maa-root <absolute MAA directory> [--stop-after-moves <k>]\n"
                         "F8 triggers one action in the foreground game. F9 stops the session.\n";
        } else {
            run_session(parse_probe_options(std::vector<std::wstring>(argv + 1, argv + argc)), hold_console);
        }
    } catch (const Error& error) {
        show_error(error);
        if (hold_console) wait_for_console_enter();
        return 2;
    } catch (const std::exception&) {
        show_error(Error("internal_error", "Unexpected local system failure."));
        if (hold_console) wait_for_console_enter();
        return 2;
    }
    if (hold_console) wait_for_console_enter();
    return 0;
}
