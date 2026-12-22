#pragma once
#include "stronghold/neural_text.hpp"
#include "stronghold/covenant_layers.hpp"
#include "stronghold/damage_share.hpp"
#include <optional>
namespace stronghold {
struct NumericObservation {
    std::string status = "unknown";
    std::optional<int> value;
    double confidence = 0;
    std::string reason = "screen_not_supported", raw_text;
    std::string model_sha256, dictionary_sha256;
};
struct StageObservation {
    std::string status = "unknown";
    std::optional<std::string> value;
    double confidence = 0;
    std::string reason = "screen_not_supported", raw_text;
    std::string model_sha256, dictionary_sha256;
};
struct Analysis {
    StageObservation stage;
    NumericObservation remaining_time;
    NumericObservation round;
    NumericObservation funds;
    LoadedCapture source;
    std::string category = "unknown", special_view, reason;
    std::vector<std::string> evidence;
    CovenantBarObservation covenant_bar;
    std::vector<CovenantLayers> covenant_layers;
    std::vector<DamageShare> damage_share;
    std::string recognizer_version = "maa-structure-core-special-v21", runtime_version, model_sha256, dictionary_sha256;
};
Analysis analyze_capture(LoadedCapture source, OcrModels& models);
Analysis analyze_capture_archive(const fs::path& directory, OcrModels& models);
}
