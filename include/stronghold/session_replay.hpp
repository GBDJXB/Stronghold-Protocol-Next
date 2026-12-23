#pragma once

#include "stronghold/capture.hpp"
#include "stronghold/state_synthesis.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace stronghold {
struct SessionRecords {
    std::vector<FrameObservation> frames;  // in source time order
    std::size_t skipped = 0;               // records without a source time
    std::optional<std::string> session;
};
// Reads every state record in the directory. Records from more than one session are rejected.
SessionRecords load_session_records(const fs::path& directory);

// The members of one output line, without the surrounding braces. Live and replayed output share them.
// Notes before first_note belong to earlier frames.
std::string synthesis_fields_json(const FrameObservation& frame, const SynthesisState& state, std::size_t first_note);
}
