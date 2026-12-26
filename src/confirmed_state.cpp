#include "stronghold/confirmed_state.hpp"
#include "stronghold/hud_swipes.hpp"

namespace stronghold {
namespace {
// Confirming a swipe takes about 3 s, and the game ignores a drag once combat has ended.
constexpr int kMinEnemiesLeftForSwipe = 4;
}

std::optional<ConfirmedClickState> confirmed_state(const Window& window, const FrameObservation& frame,
                                                   const SynthesisState& state) {
    if (state.latest_record != frame.record_id) return std::nullopt;

    ConfirmedClickState result;
    result.version = state.version;
    result.window = window;
    switch (frame.screen.category) {
    case ScreenCategory::OrdinaryInGame:
        if (!frame.stage || !frame.round) return std::nullopt;
        result.id = std::string("in_game.") + name(*frame.stage);
        if (state.view_position.value) result.view_position = ViewPositionId{name(*state.view_position.value)};
        if (*frame.stage == Stage::Rest ||
            (*frame.stage == Stage::Combat && frame.enemies_left.value_or(0) >= kMinEnemiesLeftForSwipe)) {
            result.swipe_transitions = hud_covenant_swipes(result.id, window.width, window.height,
                                                           state.view_position.value);
        }
        break;
    case ScreenCategory::SpecialInGame:
        if (!frame.screen.special_view) return std::nullopt;
        result.id = std::string("special.") + name(*frame.screen.special_view);
        break;
    case ScreenCategory::OutOfGame:
        if (frame.screen.reason.empty()) return std::nullopt;
        result.id = "out_of_game." + frame.screen.reason;
        break;
    case ScreenCategory::Unknown:
        return std::nullopt;
    }
    return result;
}
}
