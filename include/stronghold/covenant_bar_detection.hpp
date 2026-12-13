#pragma once
#include "stronghold/covenant_bar.hpp"
#include "stronghold/observation.hpp"
namespace stronghold {
// Pixel geometry only, no OCR.
CovenantRingRow detect_covenant_rings(const ReferenceView& view);
// Pure single-frame view position, docs/swipe-tool.md 「视图位置的判定」 steps 2-4.
CovenantBarObservation classify_covenant_bar(const CovenantRingRow& rings);
// UnsupportedLayout when wider than 16:9; otherwise detect and classify.
CovenantBarObservation observe_covenant_bar(const Frame& frame);
// JSON object shared by analysis output and state records; numbers round-trip exactly.
std::string covenant_bar_json(const CovenantBarObservation& observation);
}
