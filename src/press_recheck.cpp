#include "stronghold/press_recheck.hpp"

#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/observation.hpp"

#include <algorithm>
#include <cmath>

namespace stronghold {
namespace {

constexpr double kMaxAgeMs = 800;
constexpr double kMaxLatticeShiftPx = 1;
constexpr double kMaxStripDifference = 10;
constexpr Region kStrip{Anchor::Center, Dock::Top, 700, 16, 540, 48};

} // namespace

const char* name(RecheckOutcome outcome) {
    switch (outcome) {
    case RecheckOutcome::Passed: return "passed";
    case RecheckOutcome::SourceChanged: return "source_changed";
    case RecheckOutcome::Stale: return "stale";
    case RecheckOutcome::BarChanged: return "bar_changed";
    case RecheckOutcome::StripChanged: return "strip_changed";
    }
    return "";
}

PressRecheck recheck_before_press(const Capture& confirmed, const Capture& latest, std::int64_t now_100ns) {
    const auto& before = confirmed.frame;
    const auto& after = latest.frame;
    if (!same_source(confirmed.window, latest.window) ||
        before.width != confirmed.window.width || before.height != confirmed.window.height ||
        after.width != latest.window.width || after.height != latest.window.height ||
        before.width != after.width || before.height != after.height) {
        return {RecheckOutcome::SourceChanged, {}, {}};
    }

    if (after.source_time_100ns <= 0 || after.source_time_100ns > now_100ns)
        return {RecheckOutcome::Stale, {}, {}};
    const auto age_ms = frame_age_ms(after, now_100ns);
    if (after.source_time_100ns <= before.source_time_100ns || age_ms > kMaxAgeMs)
        return {RecheckOutcome::Stale, age_ms, {}};

    const auto before_bar = observe_covenant_bar(before);
    const auto after_bar = observe_covenant_bar(after);
    if (!before_bar.alignment || !after_bar.alignment || !before_bar.lattice_x || !after_bar.lattice_x ||
        before_bar.alignment != after_bar.alignment ||
        std::abs(*before_bar.lattice_x - *after_bar.lattice_x) > kMaxLatticeShiftPx) {
        return {RecheckOutcome::BarChanged, age_ms, {}};
    }

    const auto before_strip = ReferenceView(before).crop(kStrip);
    const auto after_strip = ReferenceView(after).crop(kStrip);
    int total = 0;
    for (std::size_t i = 0; i < before_strip.rgb.size(); i += 3) {
        total += std::max({
            std::abs(before_strip.rgb[i] - after_strip.rgb[i]),
            std::abs(before_strip.rgb[i + 1] - after_strip.rgb[i + 1]),
            std::abs(before_strip.rgb[i + 2] - after_strip.rgb[i + 2]),
        });
    }
    const auto difference = static_cast<double>(total) / (before_strip.width * before_strip.height);
    return {difference > kMaxStripDifference ? RecheckOutcome::StripChanged : RecheckOutcome::Passed,
            age_ms, difference};
}

} // namespace stronghold
