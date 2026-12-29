#include "stronghold/session_replay.hpp"
#include "stronghold/state.hpp"

#include <algorithm>
#include <cwchar>
#include <tuple>
#include <utility>

namespace stronghold {
namespace {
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

std::string support_json(bool present, SourceTime observed_at, const std::string& supported_by) {
    return ",\"observed_at\":" + (present ? json_value(observed_at) : "null") +
           ",\"supported_by\":" + (present ? quote_json(supported_by) : "null");
}

template <class T> std::string value_json(const TrackedField<T>& field) {
    return "{\"value\":" + json_optional(field.value) +
           support_json(field.value.has_value(), field.observed_at, field.supported_by);
}

std::string value_json(const TrackedRound& field) {
    return "{\"value\":" + json_optional(field.value) +
           support_json(field.value.has_value() || field.hidden, field.observed_at, field.supported_by) +
           ",\"hidden\":" + (field.hidden ? "true" : "false");
}

std::string tracked_json(const auto& field) {
    return value_json(field) + ",\"candidate\":" + json_optional(field.candidate) +
           ",\"candidate_reads\":" + std::to_string(field.candidate_reads) + "}";
}
}

SessionRecords load_session_records(const fs::path& directory) {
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

    SessionRecords result;
    result.frames.reserve(files.size());
    for (const auto& file : files) {
        auto frame = admit(load_state_record(file));
        if (!frame) {
            ++result.skipped;
            continue;
        }
        if (!result.session) result.session = frame->session;
        if (frame->session != *result.session) {
            throw Error("invalid_argument", "replay-states requires records from one capture session.");
        }
        result.frames.push_back(std::move(*frame));
    }
    std::stable_sort(result.frames.begin(), result.frames.end(), [](const auto& left, const auto& right) {
        return std::tie(left.captured_at, left.record_id) < std::tie(right.captured_at, right.record_id);
    });
    return result;
}

std::string synthesis_fields_json(const FrameObservation& frame, const SynthesisState& state, std::size_t first_note) {
    const auto& countdown = state.combat_end;
    auto json = "\"record_id\":" + quote_json(frame.record_id) +
        ",\"source_time_100ns\":" + json_value(frame.captured_at) +
        ",\"as_of\":" + json_value(state.as_of) +
        ",\"latest_record\":" + quote_json(state.latest_record) +
        ",\"version\":" + std::to_string(state.version) + ",\"match\":" + std::to_string(state.match) +
        ",\"screen\":{\"category\":" + quote_json(name(state.screen.category)) +
        ",\"special_view\":" + json_optional(state.screen.special_view) +
        ",\"reason\":" + quote_json(state.screen.reason) + "},\"result\":" + value_json(state.result) +
        "},\"round\":" + tracked_json(state.round) +
        ",\"funds\":" + tracked_json(state.funds) +
        ",\"stage\":" + tracked_json(state.stage) +
        ",\"combat_end\":{\"ends_at\":" + json_optional(countdown.ends_at) +
        support_json(countdown.ends_at.has_value(), countdown.observed_at, countdown.supported_by) +
        ",\"remaining_seconds\":" + json_optional(remaining_seconds(state, frame.captured_at)) +
        "},\"view_position\":" + value_json(state.view_position) + "},\"notes\":[";
    for (auto i = first_note; i < state.notes.size(); ++i) {
        if (i != first_note) json += ',';
        json += "{\"record_id\":" + quote_json(state.notes[i].record_id) +
                ",\"reason\":" + quote_json(state.notes[i].reason) + "}";
    }
    return json + "]";
}
}
