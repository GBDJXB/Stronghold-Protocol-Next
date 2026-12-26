#pragma once

#include "stronghold/click.hpp"
#include "stronghold/state_synthesis.hpp"

namespace stronghold {
// frame is the one that step() just added to state, and window is the window it was captured from.
// nullopt when the frame does not identify the screen or step() rejected it. Do not pass such a frame to the workflow.
std::optional<ConfirmedClickState> confirmed_state(const Window& window, const FrameObservation& frame,
                                                   const SynthesisState& state);
}
