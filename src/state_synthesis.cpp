#include "stronghold/state_synthesis.hpp"
#include "stronghold/state.hpp"

#include <charconv>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <tuple>
#include <utility>

namespace stronghold {
namespace {
constexpr std::int64_t ticks_per_second = 10'000'000;

template <class Enum> std::optional<Enum> parse_enum(const std::string& text,
                                                   std::initializer_list<Enum> options) {
    for (const auto option : options) {
        if (text == name(option)) return option;
    }
    return std::nullopt;
}

// The unsigned difference is exact even if the two signed times straddle zero.
std::uint64_t elapsed(SourceTime newer, SourceTime older) {
    return static_cast<std::uint64_t>(newer.qpc_100ns) - static_cast<std::uint64_t>(older.qpc_100ns);
}

bool within(SourceTime first, SourceTime second, std::int64_t tolerance) {
    if (first < second) std::swap(first, second);
    return tolerance >= 0 && elapsed(first, second) <= static_cast<std::uint64_t>(tolerance);
}

template <class T> void publish(TrackedField<T>& field, T value, const FrameObservation& frame) {
    field.value = value;
    field.observed_at = frame.captured_at;
    field.supported_by = frame.record_id;
}

void add_note(SynthesisState& state, const FrameObservation& frame, const char* reason) {
    state.notes.push_back({frame.record_id, reason});
}

// Frames without a round read never interrupt confirmation; only a different read does.
bool confirm_round(SynthesisState& state, const FrameObservation& frame, const SynthesisPolicy& policy) {
    auto& field = state.round;
    const auto last_number = field.hidden ? field.before_hidden : field.value;
    if (frame.round_hidden) {
        field = {};
        field.hidden = true;
        field.before_hidden = last_number;
        field.observed_at = frame.captured_at;
        field.supported_by = frame.record_id;
        return false;
    }
    if (!frame.round) return false;

    const auto reading = *frame.round;
    const bool reset = reading == 1 && last_number && *last_number > 1;
    if (last_number && reading < *last_number && !reset) {
        field.candidate.reset();
        field.candidate_reads = 0;
        add_note(state, frame, "round_decrease");
        return false;
    }
    if (reading == field.value) {
        field.candidate.reset();
        field.candidate_reads = 0;
        publish(field, reading, frame);
        return false;
    }

    if (reading == field.candidate) {
        ++field.candidate_reads;
    } else {
        field.candidate = reading;
        field.candidate_reads = 1;
    }
    if (field.candidate_reads < policy.round_confirmation_reads) return false;

    field = {};
    publish(field, reading, frame);
    return reset;
}

bool read_countdown(SynthesisState& state, Countdown& candidate, const FrameObservation& frame,
                    const SynthesisPolicy& policy) {
    const auto duration = *frame.remaining_seconds * ticks_per_second;
    if (duration < 0 || frame.captured_at.qpc_100ns > std::numeric_limits<std::int64_t>::max() - duration) {
        add_note(state, frame, "countdown_end_out_of_range");
        return false;
    }
    const SourceTime ends_at{frame.captured_at.qpc_100ns + duration};
    const bool confirmed = candidate.ends_at &&
        within(frame.captured_at, candidate.observed_at, policy.countdown_pair_gap_100ns) &&
        within(ends_at, *candidate.ends_at, policy.countdown_tolerance_100ns);
    candidate = {ends_at, frame.captured_at, frame.record_id};
    return confirmed;
}

// The text is the enemy progress that identified combat, such as 12/16.
std::optional<int> enemies_left(const std::string& progress) {
    int counted = 0, total = 0;
    const auto* const end = progress.data() + progress.size();
    const auto slash = std::from_chars(progress.data(), end, counted);
    if (slash.ec != std::errc{} || slash.ptr == end || *slash.ptr != '/') return std::nullopt;
    const auto last = std::from_chars(slash.ptr + 1, end, total);
    if (last.ec != std::errc{} || last.ptr != end || counted < 0 || total < counted) return std::nullopt;
    return total - counted;
}

auto published_values(const SynthesisState& state) {
    return std::tuple{state.match, state.result.value, state.round.value, state.round.hidden,
                      state.funds.value, state.stage.value, state.combat_end.ends_at, state.view_position.value};
}
}

const char* name(MatchResult result) {
    return result == MatchResult::Completed ? "completed" : "interrupted";
}

std::optional<FrameObservation> admit(const StateRecord& record) {
    const auto time = source_time_100ns(record);
    if (!time) return std::nullopt;

    FrameObservation frame;
    frame.record_id = record.id;
    frame.captured_at = SourceTime{*time};
    if (const auto* package = std::get_if<PackageFrameSource>(&record.source)) {
        frame.session = package->package_id;
    } else {
        const auto& wgc = std::get<WgcRecordSource>(record.source);
        auto directory = wgc.directory.lexically_normal();
        if (!directory.has_filename()) directory = directory.parent_path();
        frame.session = utf8(directory.parent_path().wstring());
    }

    frame.screen.category = parse_enum(record.category, {ScreenCategory::Unknown, ScreenCategory::OutOfGame,
        ScreenCategory::OrdinaryInGame, ScreenCategory::SpecialInGame}).value_or(ScreenCategory::Unknown);
    frame.screen.reason = record.reason;
    if (frame.screen.category == ScreenCategory::OutOfGame) {
        if (record.reason == reason_name(OutOfGameScreen::SettlementCompleted)) frame.settlement = MatchResult::Completed;
        if (record.reason == reason_name(OutOfGameScreen::SettlementInterrupted)) frame.settlement = MatchResult::Interrupted;
    }
    if (frame.screen.category == ScreenCategory::SpecialInGame) {
        frame.screen.special_view = parse_enum(record.special_view, {SpecialView::CovenantOverlay, SpecialView::RoleSkillOverlay});
    }
    if (frame.screen.category == ScreenCategory::OrdinaryInGame) {
        if (record.round.status == "recognized") frame.round = record.round.value;
        frame.round_hidden = record.round.status == "unknown" &&
            record.round.reason == reason_name(FieldReason::RoundHiddenQuestionMarks);
        if (record.funds.status == "recognized") frame.funds = record.funds.value;
        if (record.remaining_time.status == "recognized") frame.remaining_seconds = record.remaining_time.value;
        if (record.stage.status == "recognized" && record.stage.value) {
            frame.stage = parse_enum(*record.stage.value, {Stage::Rest, Stage::Combat, Stage::Waiting});
            if (frame.stage == Stage::Combat) frame.enemies_left = enemies_left(record.stage.raw_text);
        }
        if (record.covenant_bar.alignment && record.covenant_bar.lattice_x) {
            frame.covenant_bar = CovenantBarView{*record.covenant_bar.alignment, *record.covenant_bar.lattice_x};
        }
    }
    return frame;
}

SynthesisState step(SynthesisState state, const FrameObservation& frame, const SynthesisPolicy& policy) {
    if (!state.latest_record.empty() && frame.captured_at <= state.as_of) {
        add_note(state, frame, "non_increasing_source_time");
        return state;
    }
    const auto previous_values = published_values(state);
    const auto previous_round = state.round.value;
    const bool entering_hidden = frame.round_hidden && !state.round.hidden;
    const bool screen_changed = state.screen != frame.screen;
    state.screen = frame.screen;
    state.as_of = frame.captured_at;
    state.latest_record = frame.record_id;

    state.view_position = {};
    if (frame.screen.category == ScreenCategory::OrdinaryInGame && frame.covenant_bar && frame.stage && frame.round) {
        const auto& view = *frame.covenant_bar;
        const auto& previous = state.view_candidate;
        if (previous && previous->stage == *frame.stage && previous->round == *frame.round &&
            previous->view.alignment == view.alignment && std::abs(previous->view.lattice_x - view.lattice_x) <= 1.0) {
            publish(state.view_position, view.alignment, frame);
        }
        state.view_candidate = SynthesisState::ViewCandidate{view, *frame.stage, *frame.round};
    } else {
        state.view_candidate.reset();
    }

    if (frame.settlement) {
        publish(state.result, *frame.settlement, frame);
        state.round = {};
        state.funds = {};
        state.stage = {};
        state.combat_end = {};
        state.round_readings.clear();
    }
    if (frame.screen.category == ScreenCategory::OrdinaryInGame) {
        if (state.result.value) {
            state.result = {};
            ++state.match;
        }
        if (confirm_round(state, frame, policy)) {
            ++state.match;
            state.round_readings.clear();
            state.funds = {};
            state.stage = {};
            state.combat_end = {};
        } else {
            // A hidden round and an as-yet unknown round both use the empty readings key.
            if (entering_hidden) state.round_readings.clear();
            std::erase_if(state.round_readings, [&](const auto& entry) {
                return entry.first != state.round.value && (!entry.first || entry.first != state.round.candidate);
            });
            const auto tag = frame.round ? frame.round : state.round.value;
            if (entering_hidden || state.round.value != previous_round) state.combat_end = {};
            if (frame.stage) publish(state.stage, *frame.stage, frame);
            const bool non_combat_stage = frame.stage && frame.stage != Stage::Combat;
            if (non_combat_stage) {
                state.combat_end = {};
                for (auto& entry : state.round_readings) entry.second.countdown_candidate = {};
            }

            const bool current_round = state.round.value || state.round.hidden;
            const bool read_funds = frame.funds && (frame.round || (current_round && !state.round.candidate));
            const bool read_timer = frame.remaining_seconds && !non_combat_stage;
            if ((read_funds || read_timer) && (tag == state.round.value || tag == state.round.candidate)) {
                auto& readings = state.round_readings[tag];
                if (read_funds) publish(readings.funds, *frame.funds, frame);
                if (read_timer && read_countdown(state, readings.countdown_candidate, frame, policy) &&
                    tag == state.round.value) {
                    const auto& next = readings.countdown_candidate;
                    // Whole-second readings jitter; an agreeing reading refreshes evidence, not the end time.
                    if (state.combat_end.ends_at &&
                        within(*next.ends_at, *state.combat_end.ends_at, policy.countdown_tolerance_100ns)) {
                        state.combat_end.observed_at = next.observed_at;
                        state.combat_end.supported_by = next.supported_by;
                    } else {
                        state.combat_end = next;
                    }
                }
            }
            if (const auto current = state.round_readings.find(state.round.value); current != state.round_readings.end()) {
                state.funds = current->second.funds;
            } else {
                state.funds = {};
            }
        }
    }
    if (screen_changed || published_values(state) != previous_values) ++state.version;
    return state;
}

std::optional<int> remaining_seconds(const SynthesisState& state, SourceTime now) {
    if (!state.combat_end.ends_at) return std::nullopt;
    if (*state.combat_end.ends_at <= now) return 0;
    const auto ticks = elapsed(*state.combat_end.ends_at, now);
    const auto seconds = ticks / ticks_per_second + (ticks % ticks_per_second != 0);
    if (seconds > std::numeric_limits<int>::max()) return std::numeric_limits<int>::max();
    return static_cast<int>(seconds);
}
}
