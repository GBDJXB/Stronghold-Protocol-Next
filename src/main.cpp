#include "internal.hpp"
#include "stronghold/recognition.hpp"
#include "stronghold/analysis.hpp"
#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/state.hpp"
#include "stronghold/state_synthesis.hpp"
namespace stronghold { int run_recognition_tests(); }

#include <Windows.h>
#include <algorithm>
#include <cwchar>
#include <iostream>
#include <limits>
#include <tuple>
#include <utility>

namespace {
using namespace stronghold;
fs::path executable_path() {
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) throw Error("executable_path", "Cannot locate executable.");
    buffer.resize(length);
    return fs::path(buffer);
}
std::string error_json(const Error& error, const std::vector<Attempt>& attempts = {}) {
    std::string result = "{\"ok\":false,\"error\":{\"code\":" + quote_json(error.code) +
        ",\"message\":" + quote_json(error.what()) + "},\"attempts\":[";
    for (std::size_t i = 0; i < attempts.size(); ++i) {
        if (i) result += ',';
        const auto& a = attempts[i];
        result += "{\"method\":" + quote_json(a.method) + ",\"status\":" + quote_json(a.status) +
            ",\"code\":" + quote_json(a.code) + ",\"message\":" + quote_json(a.message) +
            ",\"duration_ms\":" + std::to_string(a.duration_ms) + "}";
    }
    return result + "]}";
}
std::uint64_t parse_hwnd(const std::wstring& text) {
    if (text.empty() || text[0] == L'-' || text[0] == L'+') throw Error("invalid_argument", "Invalid HWND.");
    try {
        std::size_t end = 0;
        const auto number = std::stoull(text, &end, text.starts_with(L"0x") || text.starts_with(L"0X") ? 16 : 10);
        if (end != text.size() || number == 0 || number > std::numeric_limits<std::uintptr_t>::max())
            throw Error("invalid_argument", "Invalid HWND.");
        return number;
    } catch (const std::invalid_argument&) { throw Error("invalid_argument", "Invalid HWND."); }
      catch (const std::out_of_range&) { throw Error("invalid_argument", "HWND is out of range."); }
}
int parse_frame_index(const std::wstring& value) {
    int index = 0;
    for (const auto digit : value) {
        if (digit<L'0' || digit>L'9' || index>(std::numeric_limits<int>::max()-(digit-L'0'))/10)
            throw Error("invalid_argument", "--frame requires a positive decimal index.");
        index=index*10+(digit-L'0');
    }
    if (index==0) throw Error("invalid_argument", "--frame requires a positive decimal index.");
    return index;
}
struct ArchiveOptions {
    fs::path archive, maa_root;
    std::optional<fs::path> state_output;
    std::optional<int> frame;
};
ArchiveOptions parse_archive_options(int argc,wchar_t** argv,bool analyze) {
    const auto usage=analyze ? "analyze-archive requires --archive <directory> --maa-root <installation>." :
        "inspect-archive requires --archive <directory>.";
    ArchiveOptions options;
    for(int i=2;i<argc;i+=2) {
        if(i+1>=argc) throw Error("invalid_argument",usage);
        const std::wstring key=argv[i], value=argv[i+1];
        if(key==L"--archive" && options.archive.empty() && !value.empty()) options.archive=value;
        else if(key==L"--frame" && !options.frame) options.frame=parse_frame_index(value);
        else if(analyze && key==L"--maa-root" && options.maa_root.empty() && !value.empty()) options.maa_root=value;
        else if(analyze && key==L"--state-output" && !options.state_output) options.state_output=fs::path(value);
        else throw Error("invalid_argument",usage);
    }
    if(options.archive.empty() || (analyze && options.maa_root.empty())) throw Error("invalid_argument",usage);
    return options;
}

std::string json_value(int value) { return std::to_string(value); }
std::string json_value(Stage value) { return quote_json(name(value)); }
std::string json_value(SpecialView value) { return quote_json(name(value)); }
std::string json_value(MatchResult value) { return quote_json(name(value)); }
std::string json_value(CovenantBarAlignment value) { return quote_json(name(value)); }
// Preserve exact tick values when a JSON consumer uses double-precision numbers.
std::string json_value(SourceTime value) { return quote_json(std::to_string(value.qpc_100ns)); }

template <class T> std::string json_optional(const std::optional<T>& value) {
    return value ? json_value(*value) : "null";
}

void write_support(bool present, SourceTime observed_at, const std::string& supported_by) {
    std::cout << ",\"observed_at\":" << (present ? json_value(observed_at) : "null")
              << ",\"supported_by\":" << (present ? quote_json(supported_by) : "null");
}

template <class T> void write_tracked(const TrackedField<T>& field) {
    std::cout << "{\"value\":" << json_optional(field.value);
    write_support(field.value.has_value(), field.observed_at, field.supported_by);
    std::cout << ",\"candidate\":" << json_optional(field.candidate)
              << ",\"candidate_reads\":" << field.candidate_reads << '}';
}

void write_replay_frame(const FrameObservation& frame, const SynthesisState& state, std::size_t first_note) {
    std::cout << "{\"type\":\"frame\",\"record_id\":" << quote_json(frame.record_id)
              << ",\"source_time_100ns\":" << json_value(frame.captured_at)
              << ",\"as_of\":" << json_value(state.as_of)
              << ",\"latest_record\":" << quote_json(state.latest_record)
              << ",\"version\":" << state.version << ",\"match\":" << state.match
              << ",\"screen\":{\"category\":" << quote_json(name(state.screen.category))
              << ",\"special_view\":" << json_optional(state.screen.special_view)
              << ",\"reason\":" << quote_json(state.screen.reason) << "},\"result\":{\"value\":" << json_optional(state.result.value);
    write_support(state.result.value.has_value(), state.result.observed_at, state.result.supported_by);
    std::cout << "},\"round\":";
    write_tracked(state.round);
    std::cout << ",\"funds\":";
    write_tracked(state.funds);
    std::cout << ",\"stage\":";
    write_tracked(state.stage);
    const auto& countdown = state.combat_end;
    std::cout << ",\"combat_end\":{\"ends_at\":" << json_optional(countdown.ends_at);
    write_support(countdown.ends_at.has_value(), countdown.observed_at, countdown.supported_by);
    std::cout << ",\"remaining_seconds\":" << json_optional(remaining_seconds(state, frame.captured_at))
              << "},\"view_position\":{\"value\":" << json_optional(state.view_position.value);
    write_support(state.view_position.value.has_value(), state.view_position.observed_at,
                  state.view_position.supported_by);
    std::cout << "},\"notes\":[";
    for (auto i = first_note; i < state.notes.size(); ++i) {
        if (i != first_note) std::cout << ',';
        std::cout << "{\"record_id\":" << quote_json(state.notes[i].record_id)
                  << ",\"reason\":" << quote_json(state.notes[i].reason) << '}';
    }
    std::cout << "]}\n";
}

void replay_states(const fs::path& directory) {
    std::error_code ec;
    if (!fs::is_directory(directory, ec)) throw Error("invalid_argument", "--records must be a readable directory.");
    std::vector<fs::path> files;
    fs::directory_iterator entry(directory, ec), end;
    for (; !ec && entry != end; entry.increment(ec)) {
        if (_wcsicmp(entry->path().extension().c_str(), L".json") != 0) continue;
        const auto status = entry->symlink_status(ec);
        if (ec) break;
        if (!fs::is_directory(status)) files.push_back(entry->path());
    }
    if (ec) throw Error("state_io", "Cannot enumerate the state records directory.");
    std::sort(files.begin(), files.end());

    std::vector<FrameObservation> frames;
    frames.reserve(files.size());
    std::size_t skipped = 0;
    std::optional<std::string> session;
    for (const auto& file : files) {
        auto frame = admit(load_state_record(file));
        if (!frame) {
            ++skipped;
            continue;
        }
        if (!session) session = frame->session;
        if (frame->session != *session) {
            throw Error("invalid_argument", "replay-states requires records from one capture session.");
        }
        frames.push_back(std::move(*frame));
    }
    std::stable_sort(frames.begin(), frames.end(), [](const auto& left, const auto& right) {
        return std::tie(left.captured_at, left.record_id) < std::tie(right.captured_at, right.record_id);
    });

    const SynthesisPolicy policy;
    std::cout << "{\"type\":\"header\",\"policy\":{\"round_confirmation_reads\":" << policy.round_confirmation_reads
              << ",\"countdown_pair_gap_100ns\":" << policy.countdown_pair_gap_100ns
              << ",\"countdown_tolerance_100ns\":" << policy.countdown_tolerance_100ns
              << ",\"funds_confirmation_reads\":1,\"stage_confirmation_reads\":1,\"countdown_confirmation_reads\":2"
              << ",\"match_reset_round\":1},\"session\":" << (session ? quote_json(*session) : "null")
              << ",\"records\":" << frames.size() << ",\"skipped\":" << skipped << "}\n";

    SynthesisState state;
    for (const auto& frame : frames) {
        const auto first_note = state.notes.size();
        state = step(std::move(state), frame, policy);
        write_replay_frame(frame, state, first_note);
    }
}

void help() {
    std::cout << "stronghold-capture capture --output <directory> [--hwnd <decimal|0xhex>]\n"
        "    [--method auto|wgc]\n"
        "stronghold-capture --check-backend\n"
        "stronghold-capture --self-test\n"
        "stronghold-capture analyze-archive --archive <directory> --maa-root <MAA installation>\n"
        "    [--state-output <directory>] [--frame <n>]\n"
        "stronghold-capture inspect-state --record <file>\n"
        "stronghold-capture replay-states --records <directory>\n"
        "stronghold-capture inspect-archive --archive <directory> [--frame <n>]\n"
        "stronghold-capture --self-test-recognition\n"
        "With --frame, --archive names an arkocr package directory and n is a 1-based frame index.\n"
        "--state-output saves a historical record for a WGC archive or an arkocr package frame.\n"
        "Captures an opaque, unobscured Arknights client area; focus is not required. No game inputs.\n";
}
}

int wmain(int argc, wchar_t** argv) {
    using namespace stronghold;
    try {
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        const auto executable = executable_path();
        if (argc >= 2 && std::wstring(argv[1]) == L"--test-worker") {
            if (argc != 3) return 7;
            if (std::wstring(argv[2]) == L"hang") { Sleep(60000); return 0; }
            return 7;
        }
        if (argc >= 2 && std::wstring(argv[1]) == L"--worker") {
            if (argc != 4) return 3;
            return worker_main(fs::absolute(argv[2]), fs::absolute(argv[3]));
        }
        if (argc == 2 && std::wstring(argv[1]) == L"--self-test-recognition") return run_recognition_tests();
        if (argc == 2 && std::wstring(argv[1]) == L"--self-test") return run_tests(executable);
        if (argc == 1 || (argc == 2 && (std::wstring(argv[1]) == L"--help" || std::wstring(argv[1]) == L"-h"))) {
            help(); return 0;
        }
        if (argc == 2 && std::wstring(argv[1]) == L"--check-backend") {
            check_wgc_support();
            std::cout << "{\"ok\":true,\"backend\":\"wgc\",\"implementation\":\"stronghold-wgc-v1\"}\n";
            return 0;
        }
        if (std::wstring(argv[1]) == L"analyze-archive") {
            const auto options=parse_archive_options(argc,argv,true);
            // Offline OCR saturates a core per process; yield to foreground apps but keep a lower caller-chosen class.
            const auto priority=GetPriorityClass(GetCurrentProcess());
            if(priority!=IDLE_PRIORITY_CLASS && priority!=BELOW_NORMAL_PRIORITY_CLASS)
                SetPriorityClass(GetCurrentProcess(),BELOW_NORMAL_PRIORITY_CLASS);
            OcrModels models(options.maa_root);
            const auto result=options.frame ? analyze_capture(load_arkocr_frame(options.archive,*options.frame),models) :
                analyze_capture_archive(options.archive,models);
            const auto state_file=options.state_output ? save_state_record(result,*options.state_output) : fs::path{};
            std::cout << "{\"ok\":true,\"frame_id\":" << quote_json(result.source.id)
                << ",\"state_record\":" << (state_file.empty()?"null":quote_json(utf8(state_file.wstring())))
                << ",\"directory\":" << quote_json(utf8(result.source.directory.wstring()))
                << ",\"observation_status\":\"historical\",\"category\":" << quote_json(result.category)
                << ",\"special_view\":" << quote_json(result.special_view)
                << ",\"reason\":" << quote_json(result.reason)
                << ",\"recognizer_version\":" << quote_json(result.recognizer_version)
                << ",\"runtime_version\":" << quote_json(result.runtime_version)
                << ",\"model_sha256\":" << quote_json(result.model_sha256)
                << ",\"dictionary_sha256\":" << quote_json(result.dictionary_sha256) << ",\"evidence\":[";
            for(size_t i=0;i<result.evidence.size();++i) {
                if(i) std::cout << ','; std::cout << quote_json(result.evidence[i]);
            }
            const auto write_numeric=[](const char* key,const NumericObservation& field) {
                std::cout << ',' << quote_json(key) << ":{\"status\":" << quote_json(field.status)
                    << ",\"value\":" << (field.value ? std::to_string(*field.value) : "null")
                    << ",\"confidence\":" << field.confidence
                    << ",\"reason\":" << quote_json(field.reason)
                    << ",\"raw_text\":" << quote_json(field.raw_text)
                    << ",\"model_sha256\":" << quote_json(field.model_sha256)
                    << ",\"dictionary_sha256\":" << quote_json(field.dictionary_sha256) << '}';
            };
            std::cout << ']';
            write_numeric("round",result.round);
            write_numeric("funds",result.funds);
            std::cout << ",\"stage\":{\"status\":" << quote_json(result.stage.status)
                << ",\"value\":" << (result.stage.value?quote_json(*result.stage.value):"null")
                << ",\"confidence\":" << result.stage.confidence
                << ",\"reason\":" << quote_json(result.stage.reason)
                << ",\"raw_text\":" << quote_json(result.stage.raw_text)
                << ",\"model_sha256\":" << quote_json(result.stage.model_sha256)
                << ",\"dictionary_sha256\":" << quote_json(result.stage.dictionary_sha256)
                << "},\"remaining_time_unit\":\"seconds\"";
            write_numeric("remaining_time",result.remaining_time);
            std::cout << ",\"covenant_bar\":" << covenant_bar_json(result.covenant_bar)
                      << ",\"covenant_layers\":" << covenant_layers_json(result.covenant_layers)
                      << ",\"damage_share\":" << damage_share_json(result.damage_share);
            std::cout << ",\"metadata\":" << result.source.metadata_json << "}\n";
            return 0;
        }
        if (std::wstring(argv[1]) == L"inspect-state") {
            if(argc!=4 || std::wstring(argv[2])!=L"--record") throw Error("invalid_argument","inspect-state requires --record <file>.");
            const auto state_json=state_record_json(load_state_record(argv[3]));
            std::cout << "{\"ok\":true,\"state\":" << state_json << "}\n"; return 0;
        }
        if (std::wstring(argv[1]) == L"replay-states") {
            if (argc != 4 || std::wstring(argv[2]) != L"--records" || argv[3][0] == L'\0') {
                throw Error("invalid_argument", "replay-states requires --records <directory>.");
            }
            replay_states(argv[3]);
            return 0;
        }
        if (std::wstring(argv[1]) == L"inspect-archive") {
            const auto options=parse_archive_options(argc,argv,false);
            const auto loaded=options.frame ? load_arkocr_frame(options.archive,*options.frame) : load_capture_archive(options.archive);
            const auto& c = loaded.capture;
            std::cout << "{\"ok\":true,\"frame_id\":" << quote_json(loaded.id)
                << ",\"directory\":" << quote_json(utf8(loaded.directory.wstring()))
                << ",\"observation_status\":\"historical\",\"width\":" << c.frame.width << ",\"height\":" << c.frame.height
                << ",\"rgb_bytes\":" << c.frame.rgb.size() << ",\"metadata\":" << loaded.metadata_json << "}\n";
            return 0;
        }
        if (std::wstring(argv[1]) != L"capture") throw Error("invalid_argument", "Unknown command; see --help.");
        fs::path output;
        std::optional<std::uint64_t> hwnd;
        std::string method = "auto";
        bool output_set = false, method_set = false;
        for (int i = 2; i < argc; ++i) {
            const std::wstring key(argv[i]);
            if (i + 1 >= argc) throw Error("invalid_argument", "Missing option value.");
            const std::wstring value(argv[++i]);
            if (key == L"--output" && !output_set) { output = fs::absolute(value); output_set = true; }
            else if (key == L"--method" && !method_set) { method = utf8(value); method_set = true; }
            else if (key == L"--hwnd" && !hwnd) hwnd = parse_hwnd(value);
            else throw Error("invalid_argument", "Unknown or duplicate option: " + utf8(key));
        }
        if (!output_set || output.empty()) throw Error("invalid_argument", "--output is required.");
        if (method != "auto" && method != "wgc")
            throw Error("invalid_argument", "Only auto or wgc is supported.");
        const auto request_started = std::chrono::steady_clock::now();
        auto window = select_window(hwnd);
        if (!window.identity_verified) std::cerr << "Limited window identity: " << window.identity_warning << '\n';
        const auto saved = capture_and_save(window, output, executable);
        const auto total_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - request_started).count();
        std::cout << "{\"ok\":true,\"frame_id\":" << quote_json(saved.id)
                  << ",\"directory\":" << quote_json(utf8(saved.directory.wstring()))
                  << ",\"raw_path\":" << quote_json(utf8((saved.directory / L"raw.png").wstring()))
                  << ",\"metadata_path\":" << quote_json(utf8((saved.directory / L"metadata.json").wstring()))
                  << ",\"frame_freshness_at_delivery_check\":" << quote_json(saved.freshness)
                  << ",\"total_duration_ms\":" << total_ms
                  << ",\"frame_age_ms_at_delivery_check\":" << (saved.delivery_age_ms >= 0 ? std::to_string(saved.delivery_age_ms) : "null") << "}\n";
        return 0;
    } catch (const AdmissionError& e) {
        std::cout << "{\"ok\":false,\"error\":{\"code\":" << quote_json(e.code)
                  << ",\"message\":" << quote_json(e.what()) << "},\"retry_after_ms\":" << e.retry_after.count()
                  << ",\"attempts\":[]}\n";
        return 2;
    } catch (const CaptureError& e) {
        std::cout << error_json(e, e.attempts) << '\n'; return 2;
    } catch (const Error& e) {
        std::cout << error_json(e) << '\n'; return 2;
    } catch (const std::exception&) {
        // std::filesystem/system messages may be locale-encoded; keep public JSON valid UTF-8.
        std::cout << "{\"ok\":false,\"error\":{\"code\":\"internal_error\",\"message\":\"Unexpected local system failure.\"},\"attempts\":[]}\n";
        return 3;
    }
}
