#pragma once

#include "stronghold/click.hpp"
#include "stronghold/covenant_bar.hpp"

namespace stronghold {
std::vector<SwipeTransition> hud_covenant_swipes(const ClickStateId& state, std::int32_t client_width,
                                               std::int32_t client_height,
                                               std::optional<CovenantBarAlignment> view_position);
}
