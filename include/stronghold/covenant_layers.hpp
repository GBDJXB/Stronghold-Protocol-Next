#pragma once
#include "stronghold/covenant_bar.hpp"
#include "stronghold/neural_text.hpp"
#include <optional>
#include <string>
#include <vector>
namespace stronghold {
class ReferenceView;

enum class CovenantLayersReason {
    CountDigits,         // layers has a value
    TemporaryDigits,     // layers_with_temporary has a value
    UnreadableName,      // the count cannot be attributed to a covenant
    NoCount,             // this covenant shows no number
    UnreadableCount,
};
// One whole ring of the HUD covenant bar, left to right.
struct CovenantLayers {
    double center = 0;  // matches an entry of CovenantRingRow::full_centers
    std::string name;   // raw caption text; matching it to a known covenant is the reader's task
    double name_confidence = 0;
    std::optional<int> layers;  // permanent layers, shown in white or light gray
    // An orange number shows permanent and temporary layers together, with no split; layers is then unknown.
    std::optional<int> layers_with_temporary;
    std::string count_text;
    double count_confidence = 0;
    CovenantLayersReason reason = CovenantLayersReason::UnreadableName;
    bool operator==(const CovenantLayers&) const = default;
};

// Number ink below a ring, isolated from the ring stroke by color. A number is drawn in one color: white or light
// gray for permanent layers, orange for a total that includes temporary layers.
struct CovenantCountInk {
    Frame glyphs;
    int pixels = 0;            // pixels of the color the glyphs were taken from
    bool temporary = false;    // the glyphs are orange
    int other_pixels = 0;      // ink of the other color, or light ink with a warm tint such as a fading orange number
    std::size_t glyph_runs = 0;
    bool touches_edge = false;
    double offset = 0;  // ink middle minus ring center, in reference pixels
};
CovenantCountInk covenant_count_ink(const ReferenceView& view, double center);
CovenantLayers parse_covenant_layers(double center, const TextObservation& name,
                                     const CovenantCountInk& ink, const TextObservation& count);
std::vector<CovenantLayers> read_covenant_layers(const ReferenceView& view, const CovenantRingRow& rings,
                                                 OcrModels& models);
const char* reason_name(CovenantLayersReason reason);
// JSON array shared by analysis output and state records.
std::string covenant_layers_json(const std::vector<CovenantLayers>& layers);
}
