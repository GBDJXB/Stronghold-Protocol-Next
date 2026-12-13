#pragma once
#include <optional>
#include <vector>
namespace stronghold {
// All x values are 1920x1080 reference pixels (center anchor, top dock).
enum class CovenantBarAlignment { LeftAligned, RightAligned, Between, Fits };
enum class CovenantBarReason {
    Recognized,          // alignment has a value
    ScreenNotSupported,  // not an ordinary in-game screen; detection did not run
    UnsupportedLayout,   // wider than 16:9 (W*1080 > H*1920): horizontal docking unmeasured
    NoRings,
    LatticeMismatch,     // centers do not fit the 120 px lattice within 2 px
    PartialRingMismatch, // a marked partial ring cannot be clipped at its adjacent lattice slot
    MissingLatticeRing,  // a lattice slot inside the visible area has no ring (overshoot)
    UnalignedEnd,        // a side without a partial ring whose end ring is not at 570/1350
};

struct CovenantRingRow {
    std::vector<double> full_centers;  // ascending
    bool partial_left = false, partial_right = false;
};

struct CovenantBarObservation {
    CovenantRingRow rings;
    std::optional<double> lattice_x;  // fitted center of the first full ring
    std::optional<CovenantBarAlignment> alignment;
    CovenantBarReason reason = CovenantBarReason::ScreenNotSupported;
};

struct CovenantBarView {
    CovenantBarAlignment alignment;
    double lattice_x;
    bool operator==(const CovenantBarView&) const = default;
};

inline const char* name(CovenantBarAlignment value) {
    switch(value) {
    case CovenantBarAlignment::LeftAligned: return "left_aligned";
    case CovenantBarAlignment::RightAligned: return "right_aligned";
    case CovenantBarAlignment::Between: return "between";
    case CovenantBarAlignment::Fits: return "fits";
    }
    return "";
}
inline const char* reason_name(CovenantBarReason value) {
    switch(value) {
    case CovenantBarReason::Recognized: return "recognized";
    case CovenantBarReason::ScreenNotSupported: return "screen_not_supported";
    case CovenantBarReason::UnsupportedLayout: return "unsupported_layout";
    case CovenantBarReason::NoRings: return "no_rings";
    case CovenantBarReason::LatticeMismatch: return "lattice_mismatch";
    case CovenantBarReason::PartialRingMismatch: return "partial_ring_mismatch";
    case CovenantBarReason::MissingLatticeRing: return "missing_lattice_ring";
    case CovenantBarReason::UnalignedEnd: return "unaligned_end";
    }
    return "";
}
}
