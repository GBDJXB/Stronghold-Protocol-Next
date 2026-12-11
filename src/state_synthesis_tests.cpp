#include "stronghold/state_synthesis.hpp"
#include "stronghold/state.hpp"
#include "test_support.hpp"

#include <utility>

namespace stronghold {
namespace {
using test_support::expect;

SourceTime seconds(std::int64_t value) { return {value * 10'000'000}; }

FrameObservation ordinary(int at, std::optional<int> round = {}, std::optional<int> funds = {},
                          std::optional<Stage> stage = {}, std::optional<int> timer = {}) {
    FrameObservation frame;
    frame.record_id = "frame-" + std::to_string(at);
    frame.session = "test-session";
    frame.captured_at = seconds(at);
    frame.screen = {ScreenCategory::OrdinaryInGame, std::nullopt, "ordinary"};
    frame.round = round;
    frame.funds = funds;
    frame.remaining_seconds = timer;
    frame.stage = stage;
    return frame;
}

struct Session {
    SynthesisPolicy policy;
    SynthesisState state;

    void add(const FrameObservation& frame) { state = step(std::move(state), frame, policy); }
};

void round_confirmation() {
    Session replay;
    replay.add(ordinary(1, 4));
    expect(!replay.state.round.value && replay.state.round.candidate == 4 &&
           replay.state.round.candidate_reads == 1, "One round read must be exposed as a candidate.");
    replay.add(ordinary(2, 5));
    expect(!replay.state.round.value && replay.state.round.candidate == 5 && replay.state.round.candidate_reads == 1,
           "A different round read must restart confirmation.");
    replay.add(ordinary(3, 4));
    auto unknown = ordinary(15, 9);
    unknown.screen = {ScreenCategory::Unknown, std::nullopt, "unknown"};
    replay.add(unknown);
    replay.add(ordinary(18));
    replay.add(ordinary(22, 4));
    expect(replay.state.round.value == 4 && !replay.state.round.candidate &&
           replay.state.round.candidate_reads == 0 && replay.state.round.observed_at == seconds(22) &&
           replay.state.round.supported_by == "frame-22",
           "Frames without a round read must not interrupt confirmation, however long the gap.");

    replay.add(ordinary(23, 3));
    expect(replay.state.round.value == 4 && replay.state.round.supported_by == "frame-22" &&
           replay.state.notes.size() == 1 && replay.state.notes.back().record_id == "frame-23" &&
           replay.state.notes.back().reason == "round_decrease", "Ordinary round decrease must be noted and ignored.");
}

void tagged_fields() {
    Session replay;
    replay.add(ordinary(1, 2));
    replay.add(ordinary(2, 2));
    replay.add(ordinary(3, {}, 5, Stage::Rest));
    expect(replay.state.funds.value == 5 && replay.state.funds.observed_at == seconds(3) &&
           replay.state.funds.supported_by == "frame-3" && replay.state.stage.value == Stage::Rest,
           "One funds and stage read must publish in the confirmed round.");
    replay.add(ordinary(4, 3));
    replay.add(ordinary(5, 3));
    expect(!replay.state.funds.value && replay.state.stage.value == Stage::Rest &&
           replay.state.stage.observed_at == seconds(3) && replay.state.stage.supported_by == "frame-3",
           "Round confirmation must invalidate old funds and retain the latest stage read.");
    replay.add(ordinary(6, 3, 0, Stage::Waiting));
    expect(replay.state.funds.value == 0 && replay.state.stage.value == Stage::Waiting,
           "New round funds and stage must publish on the first read, including zero funds.");

    replay.add(ordinary(7, 4, 9, Stage::Rest));
    expect(replay.state.funds.value == 0 && replay.state.stage.value == Stage::Rest &&
           replay.state.stage.observed_at == seconds(7) && replay.state.stage.supported_by == "frame-7",
           "An unconfirmed round must publish stage immediately and withhold funds.");
    replay.add(ordinary(8, {}, 2, Stage::Combat));
    replay.add(ordinary(9, 4));
    expect(replay.state.funds.value == 9 && replay.state.funds.observed_at == seconds(7) &&
           replay.state.funds.supported_by == "frame-7" && replay.state.stage.value == Stage::Combat &&
           replay.state.stage.observed_at == seconds(8) && replay.state.stage.supported_by == "frame-8",
           "Round confirmation must publish withheld funds and keep the latest stage evidence.");
}

void match_boundary() {
    Session replay;
    replay.add(ordinary(1, 5));
    replay.add(ordinary(2, 5, 6, Stage::Combat, 20));
    replay.add(ordinary(3, 5, {}, Stage::Combat, 19));
    expect(replay.state.combat_end.ends_at == seconds(22), "Match reset fixture must have a confirmed countdown.");
    const auto match = replay.state.match;
    replay.add(ordinary(4, 1, 8, Stage::Rest));
    expect(replay.state.match == match && replay.state.round.value == 5 &&
           replay.state.round.candidate == 1 && replay.state.funds.value == 6 &&
           replay.state.stage.value == Stage::Rest && !replay.state.combat_end.ends_at,
           "A reset candidate must update stage and countdown while preserving the confirmed match and funds.");
    replay.add(ordinary(5, 1, 9, Stage::Rest));
    expect(replay.state.match == match + 1 && replay.state.round.value == 1 &&
           replay.state.round.supported_by == "frame-5" && !replay.state.round.candidate &&
           !replay.state.funds.value && !replay.state.stage.value && !replay.state.combat_end.ends_at,
           "A confirmed reset to round one must clear the previous match fields.");
    replay.add(ordinary(6, 1, 3, Stage::Rest));
    expect(replay.state.match == match + 1 && replay.state.funds.value == 3,
           "New match readings must publish normally after the boundary.");
}

void countdown() {
    Session replay;
    replay.add(ordinary(1, 2));
    replay.add(ordinary(2, 2, {}, Stage::Combat, 20));
    expect(!remaining_seconds(replay.state, seconds(2)), "One timer reading must stay unconfirmed.");
    replay.add(ordinary(3, 2, {}, Stage::Combat, 30));
    expect(!replay.state.combat_end.ends_at, "Disagreeing timer readings must not confirm.");
    replay.add(ordinary(14, 2, {}, Stage::Combat, 19));
    expect(!replay.state.combat_end.ends_at, "Matching timer readings over ten seconds apart must not confirm.");
    auto agreeing = ordinary(15, 2, {}, Stage::Combat, 19);
    agreeing.captured_at.qpc_100ns += 5'000'000;
    replay.add(agreeing);
    expect(replay.state.combat_end.ends_at == SourceTime{345'000'000} &&
           replay.state.combat_end.observed_at == agreeing.captured_at &&
           replay.state.combat_end.supported_by == agreeing.record_id,
           "Timer agreement at the tolerance boundary must publish the later end and its evidence.");
    expect(remaining_seconds(replay.state, seconds(32)) == 3 &&
           remaining_seconds(replay.state, seconds(35)) == 0, "Remaining time must ceil and clamp at zero.");
    replay.add(ordinary(16, 2, {}, Stage::Waiting, 99));
    expect(!remaining_seconds(replay.state, seconds(16)), "Leaving combat must clear the countdown.");
    replay.add(ordinary(17, 2, {}, Stage::Combat, 17));
    expect(!replay.state.combat_end.ends_at, "Leaving combat must also discard the timer candidate.");
    replay.add(ordinary(18, 2, {}, Stage::Combat, 16));
    replay.add(ordinary(19, 3));
    expect(replay.state.combat_end.ends_at == seconds(34), "A round candidate must not clear the timer.");
    replay.add(ordinary(20, 3));
    expect(!replay.state.combat_end.ends_at, "Confirming a different round must clear its predecessor's timer.");

    Session timer_only;
    timer_only.add(ordinary(1, 2, {}, {}, 9));
    timer_only.add(ordinary(2, 2, {}, {}, 8));
    expect(timer_only.state.combat_end.ends_at == seconds(10) && !timer_only.state.stage.value,
           "Two agreeing combat timer readings must confirm even when stage is unreadable.");
}

void next_round_rest_clears_countdown() {
    Session replay;
    replay.add(ordinary(1, 2));
    replay.add(ordinary(2, 2, 6, Stage::Combat, 20));
    replay.add(ordinary(3, 2, {}, Stage::Combat, 19));
    expect(replay.state.combat_end.ends_at == seconds(22), "Rest fixture must have a confirmed countdown.");
    replay.add(ordinary(4, 4, {}, {}, 18));

    replay.add(ordinary(5, 3, 9, Stage::Rest));
    expect(replay.state.round.value == 2 && replay.state.round.candidate == 3 &&
           replay.state.funds.value == 6 && replay.state.funds.supported_by == "frame-2" &&
           replay.state.stage.value == Stage::Rest && replay.state.stage.observed_at == seconds(5) &&
           replay.state.stage.supported_by == "frame-5" && !remaining_seconds(replay.state, seconds(5)),
           "A next-round rest read must publish stage and clear the countdown immediately, retaining old funds.");

    replay.add(ordinary(6, {}, {}, {}, 16));
    expect(!replay.state.combat_end.ends_at, "Rest must discard the confirmed round's timer candidate.");
    replay.add(ordinary(7, 3));
    expect(replay.state.round.value == 3 && replay.state.funds.value == 9 &&
           replay.state.funds.supported_by == "frame-5" && replay.state.stage.value == Stage::Rest,
           "Next-round funds must publish at round confirmation.");

    replay.add(ordinary(8, 4));
    replay.add(ordinary(9, 4, {}, {}, 13));
    expect(replay.state.round.value == 4 && !replay.state.combat_end.ends_at,
           "Rest must also discard timer candidates for other unconfirmed rounds.");
}

void countdown_jitter() {
    Session replay;
    replay.add(ordinary(1, 2, {}, Stage::Combat, 30));
    replay.add(ordinary(2, 2, {}, Stage::Combat, 29));
    const auto version = replay.state.version;
    auto jitter = ordinary(3, 2, {}, Stage::Combat, 28);
    jitter.captured_at.qpc_100ns += 4'000'000;
    replay.add(jitter);
    auto agreeing = ordinary(4, 2, {}, Stage::Combat, 27);
    agreeing.captured_at.qpc_100ns += 4'000'000;
    replay.add(agreeing);
    expect(replay.state.combat_end.ends_at == seconds(31) && replay.state.version == version &&
           replay.state.combat_end.supported_by == agreeing.record_id,
           "Readings that agree with the confirmed end must keep it and the version, refreshing evidence.");
    replay.add(ordinary(5, 2, {}, Stage::Combat, 40));
    replay.add(ordinary(6, 2, {}, Stage::Combat, 39));
    expect(replay.state.combat_end.ends_at == seconds(45) && replay.state.version == version + 1,
           "A confirmed disagreeing end must replace the old one and advance the version.");
}

void screen_and_version() {
    Session replay;
    replay.add(ordinary(1, 2, 5, Stage::Combat));
    expect(replay.state.version == 1, "First screen must advance the version.");
    replay.add(ordinary(2, 2, 5, Stage::Combat, 30));
    expect(replay.state.version == 2, "Simultaneous round, funds and stage publication must advance version once.");
    replay.add(ordinary(3, 2, 5, Stage::Combat, 29));
    expect(replay.state.version == 3, "Countdown publication must advance the version.");
    replay.add(ordinary(4, 2, 5, Stage::Combat, 28));
    expect(replay.state.version == 3 && replay.state.funds.supported_by == "frame-4" &&
           replay.state.combat_end.supported_by == "frame-4" && replay.state.as_of == seconds(4),
           "Repeated values must refresh provenance without advancing version.");
    replay.add(ordinary(5, 3));
    expect(replay.state.version == 3 && replay.state.round.candidate == 3,
           "Round candidate change must not advance the version.");

    auto hidden = ordinary(6, 9, 99, Stage::Waiting, 0);
    hidden.screen = {ScreenCategory::Unknown, std::nullopt, "loading"};
    replay.add(hidden);
    hidden.captured_at = seconds(7);
    hidden.screen = {ScreenCategory::SpecialInGame, SpecialView::CovenantOverlay, "panel"};
    replay.add(hidden);
    hidden.captured_at = seconds(8);
    hidden.screen = {ScreenCategory::SpecialInGame, SpecialView::RoleSkillOverlay, "panel"};
    replay.add(hidden);
    hidden.captured_at = seconds(9);
    hidden.screen.reason = "other";
    replay.add(hidden);
    expect(replay.state.version == 7 && replay.state.screen == hidden.screen,
           "Screen category, special view and reason must all participate in version changes.");
    hidden.captured_at = seconds(10);
    hidden.screen = {ScreenCategory::OutOfGame, std::nullopt, "entry"};
    replay.add(hidden);
    expect(replay.state.version == 8 && replay.state.screen == hidden.screen &&
           replay.state.round.value == 2 && replay.state.round.candidate == 3 &&
           replay.state.funds.value == 5 && replay.state.funds.supported_by == "frame-4" &&
           replay.state.stage.value == Stage::Combat && replay.state.combat_end.ends_at == seconds(32),
           "Unknown, special and out-of-game screens must update the screen and preserve fields.");

    replay.add(ordinary(10, 3, 7));
    replay.add(ordinary(9, 3, 7));
    expect(replay.state.version == 8 && replay.state.as_of == seconds(10) &&
           replay.state.latest_record == hidden.record_id && replay.state.screen == hidden.screen &&
           replay.state.notes.size() == 2 && replay.state.notes.front().record_id == "frame-10" &&
           replay.state.notes.back().reason == "non_increasing_source_time",
           "Equal and backwards timestamps must be ignored with notes, without advancing version.");
}

void admit_record() {
    StateRecord record;
    record.id = "record";
    record.source = WgcRecordSource{"frame", {}, {}, LR"(C:\captures\session\frame\)"};
    record.source_metadata_json = R"({"source_frame":{"clock":"qpc","unit":"100ns","time":null}})";
    expect(!admit(record), "A WGC record without source time must not be admitted.");
    record.source_metadata_json = R"({"source_frame":{"clock":"qpc","unit":"100ns","time":"9007199254740993"}})";
    record.category = "special_in_game";
    record.special_view = "covenant_overlay";
    record.reason = "panel";
    auto frame = admit(record);
    expect(frame && frame->session == R"(C:\captures\session)" &&
           frame->captured_at == SourceTime{9'007'199'254'740'993} && frame->record_id == record.id &&
           frame->screen == Screen{ScreenCategory::SpecialInGame, SpecialView::CovenantOverlay, "panel"},
           "WGC admission must use the capture directory, exact ticks and typed screen.");
    record.source = PackageFrameSource{"package-test", {}, 1, 0, {}};
    record.category = "ordinary_in_game";
    record.special_view.clear();
    record.reason = "ordinary";
    record.round.status = "recognized";
    record.round.value = 3;
    record.funds.status = "unknown";
    record.funds.value = 2;
    record.stage.status = "recognized";
    record.stage.value = "combat";
    record.remaining_time.status = "recognized";
    record.remaining_time.value = 0;
    frame = admit(record);
    expect(frame && frame->session == "package-test" && frame->captured_at == SourceTime{0} &&
           frame->screen.category == ScreenCategory::OrdinaryInGame && !frame->screen.special_view &&
           frame->round == 3 && !frame->funds && frame->stage == Stage::Combat && frame->remaining_seconds == 0,
           "Package admission must use its ID and frame time and expose only recognized values.");
}
}

void run_state_synthesis_tests() {
    round_confirmation();
    tagged_fields();
    match_boundary();
    countdown();
    next_round_rest_clears_countdown();
    countdown_jitter();
    screen_and_version();
    admit_record();
}
}
