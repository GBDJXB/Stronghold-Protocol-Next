#pragma once
#include "stronghold/neural_text.hpp"
#include <cstdint>
#include <memory>
#include <optional>
namespace stronghold {
enum class Anchor { Left, Center, Right };
enum class Dock { Top, Middle, Bottom };
struct Region { Anchor anchor; Dock dock; int x, y, width, height; };
// Maps 1920x1200 reference regions onto a client frame laid out at scale
// min(W/1920, H/1080), with spare width and height given to the docked side.
class ReferenceView {
public:
    explicit ReferenceView(const Frame& source);
    Frame crop(Region region) const;
private:
    const Frame* source;
    // scale = numerator/denominator; crops work on a grid of 1/(2*denominator) source pixel.
    std::int64_t numerator, denominator;
};
// The supported layouts: UI scale at least 0.75 and aspect between the measured 4:3 and 2558x1343.
bool supported_layout(int width, int height);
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
    NumericObservation funds;
    LoadedCapture source;
    std::string category = "unknown", special_view, reason;
    std::vector<std::string> evidence;
    std::string recognizer_version = "maa-structure-core-special-v8", runtime_version, model_sha256, dictionary_sha256;
};
Analysis analyze_capture(LoadedCapture source, OcrModels& models);
Analysis analyze_capture_archive(const fs::path& directory, OcrModels& models);
}
