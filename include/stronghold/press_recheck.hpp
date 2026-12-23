#pragma once

#include "stronghold/capture.hpp"

#include <cstdint>
#include <optional>

namespace stronghold {

enum class RecheckOutcome { Passed, SourceChanged, Stale, BarChanged, StripChanged };
const char* name(RecheckOutcome outcome);

struct PressRecheck {
    RecheckOutcome outcome;
    std::optional<double> age_ms, strip_difference;
};

// confirmed is the capture behind the confirmed state; latest was captured after it.
PressRecheck recheck_before_press(const Capture& confirmed, const Capture& latest, std::int64_t now_100ns);

} // namespace stronghold
