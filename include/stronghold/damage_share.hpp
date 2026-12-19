#pragma once
#include "stronghold/neural_text.hpp"
#include <optional>
#include <string>
#include <vector>
namespace stronghold {
class ReferenceView;

enum class DamageShareReason {
    PercentDigits,  // percent has a value
    UnreadablePercent,
};
// One row of the boss fight's damage-share panel, top row first; the panel ranks operators by their share of the
// damage dealt. Each row also shows the player's name, which is never read, and the operator's portrait, which is
// not identified yet.
struct DamageShare {
    std::optional<int> percent;
    std::string text;
    double confidence = 0;
    DamageShareReason reason = DamageShareReason::UnreadablePercent;
    bool operator==(const DamageShare&) const = default;
};

// Columns of white ink in one row, left to right: a sword icon, the digits, then a percent sign.
struct DamageShareColumns {
    bool laid_out = false;  // the icon, one to three digits and the percent sign were found in that order
    int first_digit_column = 0, last_digit_column = 0;
    std::size_t digit_runs = 0;
};
DamageShareColumns split_damage_share_columns(const std::vector<bool>& ink_columns);
// The row's ink, with only the digits kept as white on black.
struct DamageShareInk {
    Frame digits;
    int pixels = 0;
    DamageShareColumns columns;
};
DamageShareInk damage_share_ink(const ReferenceView& view, int row);
DamageShare parse_damage_share(const DamageShareInk& ink, const TextObservation& digits);
// Empty unless the panel's 隐藏 toggle is readable; rows stop at the first one without ink.
std::vector<DamageShare> read_damage_share(const ReferenceView& view, OcrModels& models);
const char* reason_name(DamageShareReason reason);
// JSON array shared by analysis output and state records.
std::string damage_share_json(const std::vector<DamageShare>& rows);
}
