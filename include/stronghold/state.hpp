#pragma once
#include "stronghold/analysis.hpp"
#include <variant>
namespace stronghold {
struct WgcRecordSource { std::string frame_id, request_start, request_end; fs::path directory; };
struct PackageFrameSource {
    std::string package_id, captured_at;
    int frame_index = 0;
    std::int64_t source_time_100ns = 0;
    fs::path package_directory;
};
using StateSource = std::variant<WgcRecordSource, PackageFrameSource>;

// Compact historical snapshot. Source path is never opened on reload.
struct StateRecord {
    std::string id, saved_at, observation_status = "historical";
    StateSource source;
    std::string source_metadata_json;
    std::string category, special_view, reason, recognizer_version, runtime_version, model_sha256, dictionary_sha256;
    std::vector<std::string> evidence;
    NumericObservation round, funds, remaining_time;
    StageObservation stage;
    CovenantBarObservation covenant_bar;
    std::vector<CovenantLayers> covenant_layers;
    std::vector<DamageShare> damage_share;
};
fs::path save_state_record(const Analysis& analysis, const fs::path& output);
StateRecord load_state_record(const fs::path& file);
std::optional<std::int64_t> source_time_100ns(const StateRecord& record);
std::string state_record_json(const StateRecord& record);
}
