#pragma once

#include "stronghold/covenant_bar.hpp"
#include "stronghold/screen_rules.hpp"

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace stronghold {
struct StateRecord;

// Values are comparable only within one capture session.
struct SourceTime {
    std::int64_t qpc_100ns = 0;
    auto operator<=>(const SourceTime&) const = default;
};

struct Screen {
    ScreenCategory category = ScreenCategory::Unknown;
    std::optional<SpecialView> special_view;
    std::string reason;
    bool operator==(const Screen&) const = default;
};

enum class MatchResult { Completed, Interrupted };
const char* name(MatchResult result);

struct FrameObservation {
    std::string record_id;
    std::string session;
    SourceTime captured_at;
    Screen screen;
    std::optional<int> round, funds, remaining_seconds;
    std::optional<Stage> stage;
    // The total minus the counted enemies. Enemies that leaked are still included.
    std::optional<int> enemies_left;
    std::optional<CovenantBarView> covenant_bar;
    // Set only on the settlement page that ends a match.
    std::optional<MatchResult> settlement;
    bool round_hidden = false;
};

struct SynthesisPolicy {
    int round_confirmation_reads = 2;
    std::int64_t countdown_pair_gap_100ns = 100'000'000;
    std::int64_t countdown_tolerance_100ns = 15'000'000;
};

template <class T> struct TrackedField {
    std::optional<T> value;
    SourceTime observed_at;
    std::string supported_by;
    std::optional<T> candidate;
    int candidate_reads = 0;
};

struct TrackedRound : TrackedField<int> {
    bool hidden = false;
    // Used only for decrease and match boundary checks while the number is hidden.
    std::optional<int> before_hidden;
};

struct Countdown {
    std::optional<SourceTime> ends_at;
    SourceTime observed_at;
    std::string supported_by;
};

struct SynthesisNote {
    std::string record_id, reason;
};

struct SynthesisState {
    std::uint64_t version = 0;
    SourceTime as_of;
    std::string latest_record;
    Screen screen;
    int match = 0;
    // The result of match `match`, kept from its settlement page until the next match starts.
    TrackedField<MatchResult> result;
    TrackedRound round;
    TrackedField<int> funds;
    TrackedField<Stage> stage;
    Countdown combat_end;
    TrackedField<CovenantBarAlignment> view_position;
    std::vector<SynthesisNote> notes;

private:
    struct ViewCandidate {
        CovenantBarView view;
        Stage stage;
        int round;
    };
    std::optional<ViewCandidate> view_candidate;

    struct RoundReadings {
        TrackedField<int> funds;
        Countdown countdown_candidate;
    };

    // Keep withheld readings by the observed round until that round is confirmed.
    std::map<std::optional<int>, RoundReadings> round_readings;
    friend SynthesisState step(SynthesisState, const FrameObservation&, const SynthesisPolicy&);
};

std::optional<FrameObservation> admit(const StateRecord&);
// The caller supplies observations from a single session.
SynthesisState step(SynthesisState, const FrameObservation&, const SynthesisPolicy&);
std::optional<int> remaining_seconds(const SynthesisState&, SourceTime now);
}
