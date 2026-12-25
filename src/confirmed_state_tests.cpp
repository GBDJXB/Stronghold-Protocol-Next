#include "stronghold/confirmed_state.hpp"
#include "test_support.hpp"

#include <utility>

namespace stronghold {
namespace {
using test_support::expect;
using test_support::fixture_window;
using Alignment = CovenantBarAlignment;

FrameObservation frame(int at, Stage stage = Stage::Rest, Alignment alignment = Alignment::LeftAligned) {
    FrameObservation result;
    result.record_id = "frame-" + std::to_string(at);
    result.session = "test";
    result.captured_at = {static_cast<std::int64_t>(at) * 10'000'000};
    result.screen = {ScreenCategory::OrdinaryInGame, std::nullopt, "ordinary"};
    result.round = 5;
    result.stage = stage;
    if (stage == Stage::Combat) result.enemies_left = 4;
    result.covenant_bar = CovenantBarView{alignment, alignment == Alignment::LeftAligned ? 570.0 : 630.0};
    return result;
}

struct Session {
    SynthesisState state;
    void add(const FrameObservation& observation) { state = step(std::move(state), observation, {}); }
};

void assembly() {
    const auto window = fixture_window(1920, 1080);
    for (const auto stage : {Stage::Rest, Stage::Combat, Stage::Waiting}) {
        Session session;
        auto first = frame(1, stage);
        session.add(first);
        auto result = confirmed_state(window, first, session.state);
        expect(result && result->id == ClickStateId{std::string("in_game.") + name(stage)} &&
               !result->view_position && result->swipe_transitions.empty(),
               "The first ordinary frame must identify the stage without publishing a view.");
        auto second = frame(2, stage);
        session.add(second);
        result = confirmed_state(window, second, session.state);
        expect(result && result->version == session.state.version && result->window.hwnd == window.hwnd &&
               result->window.width == window.width && result->window.height == window.height &&
               result->view_position == ViewPositionId{"left_aligned"} && result->transitions.empty() &&
               result->network_outcomes.empty(), "Published ordinary state must preserve its values.");
        if (stage == Stage::Waiting) {
            expect(result->swipe_transitions.empty(), "Waiting must offer no swipes.");
        } else {
            expect(result->swipe_transitions.size() == 1 &&
                   result->swipe_transitions.front().id == ClickTransitionId{"hud.covenants.to_end"} &&
                   result->swipe_transitions.front().source_state == result->id,
                   "A left-aligned rest or combat state must offer only to_end.");
        }
    }
    for (const std::optional<int> left : {std::optional<int>{}, {0}, {3}, {4}, {30}}) {
        Session combat;
        combat.add(frame(1, Stage::Combat));
        auto ending = frame(2, Stage::Combat);
        ending.enemies_left = left;
        combat.add(ending);
        const auto result = confirmed_state(window, ending, combat.state);
        expect(result && result->view_position == ViewPositionId{"left_aligned"},
               "Combat near its end must still be confirmed with its view.");
        expect(result->swipe_transitions.size() == (left >= 4 ? 1U : 0U),
               "Combat must offer a swipe only while at least four enemies are left.");
    }
    Session session;
    session.add(frame(1));
    auto missing = frame(2);
    missing.stage.reset();
    session.add(missing);
    expect(!confirmed_state(window, missing, session.state), "A carried stage must not identify this frame.");
    missing = frame(3);
    missing.round.reset();
    session.add(missing);
    expect(!confirmed_state(window, missing, session.state), "A frame without a round must be rejected.");
    auto other = frame(4);
    other.screen = {ScreenCategory::SpecialInGame, SpecialView::CovenantOverlay, "panel"};
    session.add(other);
    auto result = confirmed_state(window, other, session.state);
    expect(result && result->id == ClickStateId{"special.covenant_overlay"} &&
           !result->view_position && result->swipe_transitions.empty(), "Overlay state was assembled incorrectly.");
    other = frame(5);
    other.screen = {ScreenCategory::OutOfGame, std::nullopt, "match_settlement_completed"};
    session.add(other);
    result = confirmed_state(window, other, session.state);
    expect(result && result->id == ClickStateId{"out_of_game.match_settlement_completed"} &&
           !result->view_position && result->swipe_transitions.empty(), "Settlement state was assembled incorrectly.");
    other = frame(6);
    other.screen = {ScreenCategory::OutOfGame, std::nullopt, ""};
    session.add(other);
    expect(!confirmed_state(window, other, session.state), "An empty out-of-game reason must be rejected.");
    other = frame(7);
    other.screen = {ScreenCategory::Unknown, std::nullopt, "loading"};
    session.add(other);
    expect(!confirmed_state(window, other, session.state), "Unknown screen must be rejected.");
    other = frame(8);
    other.screen = {ScreenCategory::SpecialInGame, std::nullopt, "panel"};
    session.add(other);
    expect(!confirmed_state(window, other, session.state), "A special screen without a view must be rejected.");
    other = frame(9);
    other.captured_at = {80'000'000};
    session.add(other);
    expect(!confirmed_state(window, other, session.state), "A frame rejected by synthesis must be rejected.");
}

class Clock final : public ClickClock {
public:
    ClickMonotonicTime now = 20'000'001;
    ClickMonotonicTime now_100ns() const override { return now; }
};

class Authority final : public ClickResumeAuthority {
public:
    bool authorize_operator_resume(const ClickRequestId&, const ClickAuthorizationId&, std::string&) override {
        return false;
    }
};

class Input final : public ClickInput, public SwipeInput {
public:
    explicit Input(Clock& clock) : clock_(clock) {}
    Window inspect_target(const Window& window) override { return window; }
    InputReport press(const ClickSubmission&) noexcept override { return {InputOutcome::applied, {}}; }
    InputReport release(const ClickSubmission&) noexcept override { return {InputOutcome::applied, {}}; }
    ClickMonotonicTime step_100ns() const noexcept override { return 100'000; }
    InputReport press(const SwipeSubmission&) noexcept override { return {InputOutcome::applied, {}}; }
    InputReport move(const SwipeSubmission&, ClientPoint) noexcept override { return {InputOutcome::applied, {}}; }
    InputReport release(const SwipeSubmission&) noexcept override { return {InputOutcome::applied, {}}; }
    SwipeWait wait_until(ClickMonotonicTime deadline, const std::atomic_bool&) noexcept override {
        clock_.now = deadline;
        return SwipeWait::reached;
    }
private:
    Clock& clock_;
};

void workflow() {
    for (const bool overlay : {false, true}) {
        const auto window = fixture_window(1920, 1080);
        Session session;
        session.add(frame(1));
        auto current = frame(2);
        session.add(current);
        const auto state = confirmed_state(window, current, session.state).value();
        Clock clock;
        Input input(clock);
        Authority authority;
        std::atomic_bool stop{false};
        ClickWorkflow workflow{input, input, stop, clock, authority};
        expect(workflow.observe({"seed", state, 20'000'000, false}).accepted, "Seed state must be accepted.");
        const auto submitted = workflow.swipe({"drag", window, state.id, state.version, "hud.covenants.to_end"});
        expect(submitted.submitted, "The fake swipe must be submitted.");
        current = frame(3, Stage::Rest, Alignment::RightAligned);
        if (overlay) current.screen = {ScreenCategory::SpecialInGame, SpecialView::CovenantOverlay, "panel"};
        session.add(current);
        clock.now = 30'000'000;
        auto observed = workflow.observe({"drag", confirmed_state(window, current, session.state).value(), clock.now, false});
        if (overlay) {
            expect(observed.code == "unexpected_state" && observed.paused, "An overlay must pause confirmation.");
        } else {
            expect(observed.waiting && !observed.settled, "The first right-aligned frame must keep waiting.");
            current = frame(4, Stage::Rest, Alignment::RightAligned);
            session.add(current);
            clock.now = 40'000'000;
            observed = workflow.observe({"drag", confirmed_state(window, current, session.state).value(), clock.now, false});
            expect(observed.code == "confirmed" && observed.settled, "The second right-aligned frame must confirm.");
        }
    }
}
}

void run_confirmed_state_tests() {
    assembly();
    workflow();
}
}
