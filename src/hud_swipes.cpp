#include "stronghold/hud_swipes.hpp"

namespace stronghold {
std::vector<SwipeTransition> hud_covenant_swipes(const ClickStateId& state, std::int32_t client_width,
                                               std::int32_t client_height,
                                               std::optional<CovenantBarAlignment> view_position) {
    constexpr std::int64_t reference_width = 1920;
    constexpr std::int64_t reference_height = 1080;
    constexpr ClickMonotonicTime travel_100ns = 2'000'000;
    const std::int64_t width = client_width;
    const std::int64_t height = client_height;
    using Alignment = CovenantBarAlignment;
    if (state.empty() || !view_position || *view_position == Alignment::Fits ||
        width * 4 < reference_width * 3 || height <= 0 ||
        width * reference_height > height * reference_width || width * 3 < height * 4) {
        return {};
    }

    // At supported ratios the width fixes the scale, leaving zero horizontal offset from the center anchor.
    const auto scaled = [width](std::int64_t reference, std::int64_t rounding) {
        return static_cast<std::int32_t>((reference * width + rounding) / reference_width);
    };
    // Round the safe rectangle inward (ceil left/top, floor right/bottom) and the endpoints to nearest.
    const ClientRect safe_region{scaled(530, reference_width - 1), scaled(94, reference_width - 1),
                                 scaled(1390, 0), scaled(170, 0)};
    const auto path_y = scaled(132, reference_width / 2);
    const ClientPoint left{scaled(550, reference_width / 2), path_y};
    const ClientPoint right{scaled(1370, reference_width / 2), path_y};
    const ViewPositionId from{name(*view_position)};
    std::vector<SwipeTransition> transitions;
    if (*view_position == Alignment::LeftAligned || *view_position == Alignment::Between) {
        transitions.push_back({"hud.covenants.to_end", state, safe_region, {right, left, travel_100ns},
                               ShiftView{from, name(Alignment::RightAligned)}});
    }
    if (*view_position == Alignment::RightAligned || *view_position == Alignment::Between) {
        transitions.push_back({"hud.covenants.to_start", state, safe_region, {left, right, travel_100ns},
                               ShiftView{from, name(Alignment::LeftAligned)}});
    }
    return transitions;
}
}
