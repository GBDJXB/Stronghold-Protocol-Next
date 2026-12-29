#include "stronghold/state_synthesis.hpp"
#include "stronghold/session_replay.hpp"
#include "stronghold/state.hpp"
#include "test_support.hpp"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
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

FrameObservation hidden_round(int at, std::optional<int> funds = {}) {
    auto frame = ordinary(at, {}, funds);
    frame.round_hidden = true;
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

void hidden_round_combat() {
    Session replay;
    replay.add(ordinary(1, 14, 6, Stage::Combat, 30));
    replay.add(ordinary(2, 14, {}, Stage::Combat, 29));
    replay.add(ordinary(3, 15, 9));
    replay.add(hidden_round(4, 8));
    const auto& state = replay.state;
    expect(state.round.hidden && !state.round.value && !state.round.candidate && state.round.candidate_reads == 0 &&
           state.round.observed_at == seconds(4) && state.round.supported_by == "frame-4" &&
           state.funds.value == 8 && state.funds.supported_by == "frame-4" &&
           !state.combat_end.ends_at && state.stage.value == Stage::Combat,
           "The first hidden mark must replace the round and its readings, keeping the stage.");
    replay.add(hidden_round(5));
    auto unknown = ordinary(6);
    unknown.screen = {ScreenCategory::Unknown, {}, "unknown"};
    replay.add(unknown);
    auto special = ordinary(7);
    special.screen = {ScreenCategory::SpecialInGame, SpecialView::CovenantOverlay, "panel"};
    replay.add(special);
    expect(state.round.hidden && state.funds.value == 8 && state.funds.supported_by == "frame-4",
           "Repeated marks and intervening screens must preserve hidden-round funds.");
    replay.add(ordinary(8, {}, 0, Stage::Rest));
    expect(state.funds.value == 0 && state.funds.supported_by == "frame-8",
           "Unreadable round digits must allow new funds while hidden.");
    for (int at : {9, 10}) {
        auto boss = ordinary(at, {}, {}, Stage::Combat, 40 - at);
        boss.screen.reason = reason_name(OrdinaryReason::BossCombatStructure);
        replay.add(boss);
    }
    expect(state.round.hidden && !state.round.value && state.round.observed_at == seconds(5) &&
           state.round.supported_by == "frame-5" && state.stage.value == Stage::Combat &&
           state.combat_end.ends_at == seconds(40), "Boss combat must keep the latest mark and confirm its own timer.");
    replay.add(ordinary(11, 15));
    replay.add(ordinary(12, {}, 7));
    expect(state.round.hidden && !state.round.value && state.round.candidate == 15 && state.funds.value == 0,
           "A candidate must keep the round hidden and prevent untagged funds from publishing.");
    replay.add(ordinary(13, 15));
    expect(!state.round.hidden && state.round.value == 15 && !state.funds.value && !state.combat_end.ends_at,
           "Confirming a visible round must discard hidden readings and never revive abandoned funds.");
}

void hidden_round_boundaries() {
    Session replay;
    replay.add(ordinary(1, 14));
    replay.add(ordinary(2, 14, 7));
    replay.add(hidden_round(3));
    expect(!replay.state.funds.value, "Entering a hidden round without funds must drop the old funds.");
    replay.add(hidden_round(4, 5));
    replay.add(ordinary(5, 13, 9));
    expect(replay.state.round.hidden && !replay.state.round.candidate && replay.state.funds.value == 5 &&
           replay.state.notes.size() == 1 && replay.state.notes.back().reason == "round_decrease",
           "A repeated mark must preserve the last number for decrease checks.");
    replay.add(ordinary(6, 14, 4));
    expect(replay.state.round.hidden && replay.state.round.candidate == 14 && replay.state.funds.value == 5,
           "Even the previous number must be confirmed again, with its funds withheld.");
    replay.add(ordinary(7, 14));
    expect(!replay.state.round.hidden && replay.state.round.value == 14 && replay.state.funds.value == 4,
           "Two reads of the previous number must confirm it and release its funds.");

    const auto match = replay.state.match;
    replay.add(hidden_round(8, 6));
    replay.add(ordinary(9, 1, 3, Stage::Rest));
    expect(replay.state.match == match && replay.state.round.hidden && replay.state.round.candidate == 1,
           "One read of round one must not start a new match.");
    replay.add(ordinary(10, 1, 3, Stage::Rest));
    expect(replay.state.match == match + 1 && !replay.state.round.hidden && replay.state.round.value == 1 &&
           !replay.state.stage.value && !replay.state.funds.value,
           "A confirmed reset after a hidden round must clear the old match.");
}

void hidden_round_version() {
    Session replay;
    replay.add(ordinary(1));
    const auto version = replay.state.version;
    replay.add(hidden_round(2));
    expect(replay.state.version == version + 1, "Hiding an unknown round alone must advance the version.");
    replay.add(hidden_round(3));
    replay.add(ordinary(4, 1));
    expect(replay.state.version == version + 1 && replay.state.round.supported_by == "frame-3",
           "Refreshing hidden evidence and adding a candidate must not advance the version.");
    replay.add(ordinary(5, 1));
    expect(replay.state.version == version + 2 && replay.state.match == 0 && replay.state.round.value == 1 &&
           !replay.state.round.hidden, "Without an earlier number, round one must confirm in the current match.");
}

void hidden_round_json() {
    using namespace winrt::Windows::Data::Json;
    Session replay;
    const auto round_json = [&](const FrameObservation& frame) {
        replay.add(frame);
        const auto fields = synthesis_fields_json(frame, replay.state, 0);
        return JsonObject::Parse(winrt::to_hstring("{" + fields + "}")).GetNamedObject(L"round");
    };
    const auto unknown = round_json(ordinary(1));
    expect(!unknown.GetNamedBoolean(L"hidden") && unknown.GetNamedValue(L"observed_at").ValueType() == JsonValueType::Null &&
           unknown.GetNamedValue(L"supported_by").ValueType() == JsonValueType::Null,
           "An unknown round must have no evidence and an explicit false hidden flag.");
    replay.add(ordinary(2, 14));
    const auto visible = round_json(ordinary(3, 14));
    expect(!visible.GetNamedBoolean(L"hidden") && visible.GetNamedNumber(L"value") == 14 &&
           visible.GetNamedString(L"supported_by") == L"frame-3", "A visible round must serialize its number and evidence.");
    replay.add(hidden_round(4));
    const auto hidden = round_json(ordinary(5, 15));
    expect(hidden.GetNamedBoolean(L"hidden") && hidden.GetNamedValue(L"value").ValueType() == JsonValueType::Null &&
           hidden.GetNamedString(L"observed_at") == L"40000000" && hidden.GetNamedString(L"supported_by") == L"frame-4" &&
           hidden.GetNamedNumber(L"candidate") == 15 && hidden.Size() == 6,
           "A pending number must leave the hidden mark and its evidence in replay JSON.");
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
    expect(replay.state.funds.value == 0 && replay.state.funds.observed_at == seconds(6) &&
           replay.state.funds.supported_by == "frame-6",
           "Funds without a round read must not replace confirmed funds while a round is pending.");
    replay.add(ordinary(9, 4));
    expect(replay.state.funds.value == 9 && replay.state.funds.observed_at == seconds(7) &&
           replay.state.funds.supported_by == "frame-7" && replay.state.stage.value == Stage::Combat &&
           replay.state.stage.observed_at == seconds(8) && replay.state.stage.supported_by == "frame-8",
           "Round confirmation must publish withheld funds and keep the latest stage evidence.");
}

void funds_before_round_confirmation() {
    Session replay;
    replay.add(ordinary(1, {}, 7, {}, 9));
    expect(!replay.state.funds.value, "Funds with no known round must not publish.");
    replay.add(ordinary(2, {}, {}, {}, 8));
    expect(!replay.state.round.value && replay.state.combat_end.ends_at == seconds(10) && !replay.state.funds.value,
           "Two agreeing timer reads must confirm before the round is known.");
    replay.add(ordinary(3, 1));
    replay.add(ordinary(4, 1));
    expect(replay.state.round.value == 1 && !replay.state.funds.value,
           "Round confirmation must not publish earlier funds with no known round.");

    Session hidden;
    hidden.add(ordinary(1, {}, {}, Stage::Combat, 9));
    hidden.add(ordinary(2, {}, {}, Stage::Combat, 8));
    hidden.add(hidden_round(3));
    hidden.add(ordinary(4, {}, {}, Stage::Combat, 6));
    expect(!hidden.state.combat_end.ends_at, "A hidden round must discard timer evidence even without a prior number.");
}

void abandoned_round_funds() {
    Session replay;
    replay.add(ordinary(1, 1));
    replay.add(ordinary(2, 1));
    replay.add(ordinary(3, 3, 7));
    replay.add(ordinary(4, 2, 9));
    replay.add(ordinary(5, 2, 9));
    replay.add(ordinary(6, 3));
    replay.add(ordinary(7, 3));
    expect(replay.state.round.value == 3 && !replay.state.funds.value,
           "A confirmed round must not publish funds from an abandoned candidate.");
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

void settlement_boundary() {
    const auto settlement = [](int at, MatchResult result) {
        FrameObservation frame;
        frame.record_id = "frame-" + std::to_string(at);
        frame.session = "test-session";
        frame.captured_at = seconds(at);
        frame.screen = {ScreenCategory::OutOfGame, std::nullopt, "settlement"};
        frame.settlement = result;
        return frame;
    };
    Session replay;
    replay.add(ordinary(1, 4));
    replay.add(ordinary(2, 4, 6, Stage::Combat, 20));
    replay.add(ordinary(3, 4, {}, Stage::Combat, 19));
    replay.add(ordinary(4, 5, 9));
    const auto match = replay.state.match;
    replay.add(settlement(10, MatchResult::Interrupted));
    expect(replay.state.match == match && replay.state.result.value == MatchResult::Interrupted &&
           replay.state.result.supported_by == "frame-10" && !replay.state.round.value &&
           !replay.state.round.candidate && !replay.state.funds.value && !replay.state.stage.value &&
           !replay.state.combat_end.ends_at, "The settlement page must publish the result and end the match.");
    const auto version = replay.state.version;
    replay.add(settlement(11, MatchResult::Interrupted));
    expect(replay.state.version == version && replay.state.match == match &&
           replay.state.result.supported_by == "frame-11", "A repeated settlement page must only refresh its evidence.");
    auto entry = settlement(12, MatchResult::Interrupted);
    entry.settlement.reset();
    entry.screen.reason = "entry";
    replay.add(entry);
    expect(replay.state.result.value == MatchResult::Interrupted, "Leaving the settlement page must keep the result.");

    replay.add(ordinary(20, 5, 3, Stage::Rest));
    expect(replay.state.match == match + 1 && !replay.state.result.value && !replay.state.round.value &&
           replay.state.round.candidate == 5 && replay.state.round.candidate_reads == 1 && !replay.state.funds.value,
           "The next match must start without readings from the ended one.");
    replay.add(ordinary(21, 5, 3, Stage::Rest));
    expect(replay.state.match == match + 1 && replay.state.round.value == 5 && replay.state.funds.value == 3,
           "The next match must confirm its own values and count once.");

    // Round 5 funds were read but still withheld when the match ended.
    Session withheld;
    withheld.add(ordinary(1, 4));
    withheld.add(ordinary(2, 4, 6));
    withheld.add(ordinary(3, 5, 9));
    withheld.add(settlement(10, MatchResult::Completed));
    withheld.add(ordinary(20, 5));
    withheld.add(ordinary(21, 5));
    expect(withheld.state.round.value == 5 && !withheld.state.funds.value,
           "Funds withheld from the ended match must not appear in the next one.");

    withheld.add(hidden_round(22, 6));
    withheld.add(settlement(23, MatchResult::Completed));
    expect(!withheld.state.round.hidden && !withheld.state.round.value && !withheld.state.funds.value,
           "Settlement must clear a hidden round.");
    withheld.add(hidden_round(24));
    withheld.add(ordinary(25, 2));
    withheld.add(ordinary(26, 2));
    expect(withheld.state.round.value == 2 && withheld.state.notes.empty(),
           "The previous match's number must not constrain a new match that starts hidden.");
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

using Alignment = CovenantBarAlignment;

FrameObservation hud_frame(int at, Alignment alignment, double lattice_x,
                           int round = 5, Stage stage = Stage::Rest) {
    auto frame = ordinary(at, round, {}, stage);
    frame.covenant_bar = CovenantBarView{alignment, lattice_x};
    return frame;
}

void covenant_bar_debounce() {
    Session replay;
    replay.add(hud_frame(27, Alignment::Between, 575));
    expect(!replay.state.view_position.value, "One HUD frame must not publish a view.");
    replay.add(hud_frame(28, Alignment::RightAligned, 629.45));
    expect(!replay.state.view_position.value, "A moving frame crossing alignment must not publish a view.");
    replay.add(hud_frame(29, Alignment::Between, 580));
    expect(!replay.state.view_position.value, "An intervening alignment must interrupt the previous candidate.");

    replay.add(hud_frame(49, Alignment::LeftAligned, 570.86));
    expect(!replay.state.view_position.value, "The first left-aligned frame must not publish a view.");
    const auto version = replay.state.version;
    replay.add(hud_frame(50, Alignment::LeftAligned, 570));
    expect(replay.state.view_position.value == Alignment::LeftAligned &&
           replay.state.view_position.supported_by == "frame-50" &&
           replay.state.view_position.observed_at == seconds(50) && replay.state.version == version + 1,
           "F49 and F50 must publish left alignment with the newer evidence and advance the version.");
    replay.add(hud_frame(51, Alignment::LeftAligned, 571));
    expect(replay.state.view_position.value == Alignment::LeftAligned &&
           replay.state.view_position.supported_by == "frame-51" && replay.state.version == version + 1,
           "Jitter of exactly one pixel must refresh evidence without advancing version.");
    replay.add(hud_frame(52, Alignment::LeftAligned, 569.9));
    expect(!replay.state.view_position.value && replay.state.view_position.supported_by.empty() &&
           replay.state.version == version + 2, "Jitter above one pixel must clear the view and advance version.");
    replay.add(hud_frame(53, Alignment::RightAligned, 630));
    expect(!replay.state.view_position.value && replay.state.version == version + 2,
           "Changing an unpublished candidate must not advance version.");
    replay.add(hud_frame(54, Alignment::RightAligned, 630));
    expect(replay.state.view_position.value == Alignment::RightAligned && replay.state.version == version + 3,
           "A replacement view must publish after two agreeing frames.");
}

void covenant_bar_context_resets() {
    Session replay;
    const auto add_view = [&](int at, int round = 5, Stage stage = Stage::Rest) {
        replay.add(hud_frame(at, Alignment::LeftAligned, 570, round, stage));
    };
    add_view(1);
    auto overlay = hud_frame(2, Alignment::LeftAligned, 570);
    overlay.screen = {ScreenCategory::SpecialInGame, SpecialView::CovenantOverlay, "panel"};
    replay.add(overlay);
    expect(!replay.state.view_position.value, "A non-ordinary frame must not publish a HUD view.");
    add_view(3);
    expect(!replay.state.view_position.value, "Returning from an overlay must begin a new pair.");
    replay.add(overlay);
    add_view(4);
    expect(replay.state.view_position.value == Alignment::LeftAligned,
           "An out-of-order frame must not interrupt an admitted HUD pair.");
    add_view(5, 5, Stage::Combat);
    expect(!replay.state.view_position.value, "A stage change must clear the prior view.");
    add_view(6, 6, Stage::Combat);
    expect(!replay.state.view_position.value, "An observed round change must interrupt the pair.");
    add_view(7, 6, Stage::Combat);
    expect(replay.state.view_position.value == Alignment::LeftAligned,
           "Consecutive frames in the new round must publish.");
    replay.add(ordinary(8, 6, {}, Stage::Combat));
    expect(!replay.state.view_position.value, "A frame without HUD evidence must clear the prior view.");
    add_view(9, 6, Stage::Combat);
    expect(!replay.state.view_position.value, "A frame without HUD evidence must also clear the candidate.");
    auto no_round = hud_frame(10, Alignment::LeftAligned, 570, 6, Stage::Combat);
    no_round.round.reset();
    replay.add(no_round);
    no_round.captured_at = seconds(11);
    replay.add(no_round);
    expect(!replay.state.view_position.value, "Two HUD frames without an observed round must not publish.");
    add_view(12, 6, Stage::Combat);
    add_view(13, 6, Stage::Combat);
    expect(replay.state.view_position.value == Alignment::LeftAligned,
           "HUD frames with an observed stage must publish.");
    auto no_stage = hud_frame(14, Alignment::LeftAligned, 570, 6, Stage::Combat);
    no_stage.stage.reset();
    replay.add(no_stage);
    expect(!replay.state.view_position.value, "A HUD frame without an observed stage must clear the view.");
    add_view(15, 6, Stage::Combat);
    expect(!replay.state.view_position.value, "A HUD frame without an observed stage must clear the candidate.");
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
    expect(!frame->settlement, "Only a settlement page may carry a match result.");
    record.category = "out_of_game";
    record.special_view.clear();
    record.reason = "match_settlement_completed";
    expect(admit(record).value().settlement == MatchResult::Completed, "A completed settlement must be admitted.");
    record.reason = "match_settlement_interrupted";
    expect(admit(record).value().settlement == MatchResult::Interrupted, "An interrupted settlement must be admitted.");
    record.reason = "protocol_entry_text_anchors";
    expect(!admit(record).value().settlement, "The protocol entry must not end a match.");
    record.source = PackageFrameSource{"package-test", {}, 1, 0, {}};
    record.category = "ordinary_in_game";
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
    for (const auto& [text, left] : {std::pair<const char*, std::optional<int>>{"12/16", 4}, {"0/30", 30}, {"16/16", 0},
             {"", {}}, {"12", {}}, {"12/", {}}, {"/16", {}}, {"17/16", {}}, {"-1/16", {}}, {"12/16x", {}},
             {"12/99999999999", {}}}) {
        record.stage.raw_text = text;
        expect(admit(record).value().enemies_left == left, "Enemies left must come from a complete progress reading.");
    }
    record.stage.raw_text = "12/16";
    record.stage.value = "rest";
    expect(!admit(record).value().enemies_left, "Only combat has enemies left.");
    record.stage.value = "combat";

    record.covenant_bar.alignment = Alignment::LeftAligned;
    expect(!admit(record).value().covenant_bar, "An alignment without a lattice position must not be admitted.");
    record.covenant_bar.alignment.reset();
    record.covenant_bar.lattice_x = 570.86;
    expect(!admit(record).value().covenant_bar, "A lattice position without an alignment must not be admitted.");
    record.covenant_bar.alignment = Alignment::LeftAligned;
    expect(admit(record).value().covenant_bar == CovenantBarView{Alignment::LeftAligned, 570.86},
           "Admission must copy the observed alignment and full-precision lattice position.");

    record.round.status = "unknown";
    record.round.value.reset();
    record.round.reason = reason_name(FieldReason::RoundCoveredByBossBar);
    expect(!admit(record).value().round_hidden, "A covered round box must not count as a hidden mark.");
    record.round.reason = reason_name(FieldReason::RoundHiddenQuestionMarks);
    expect(admit(record).value().round_hidden, "Admission must preserve the hidden mark in ordinary play.");
    record.category = "special_in_game";
    expect(!admit(record).value().round_hidden, "Special screens must not supply hidden marks.");
}
}

void run_state_synthesis_tests() {
    round_confirmation();
    hidden_round_combat();
    hidden_round_boundaries();
    hidden_round_version();
    hidden_round_json();
    tagged_fields();
    funds_before_round_confirmation();
    abandoned_round_funds();
    match_boundary();
    settlement_boundary();
    countdown();
    next_round_rest_clears_countdown();
    countdown_jitter();
    screen_and_version();
    covenant_bar_debounce();
    covenant_bar_context_resets();
    admit_record();
}
}
