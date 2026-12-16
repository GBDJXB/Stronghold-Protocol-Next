#include "stronghold/hud_swipes.hpp"
#include "test_support.hpp"

namespace stronghold {
namespace {
using Alignment = CovenantBarAlignment;
using test_support::expect;
using test_support::fixture_window;

const ClickStateId source{"ordinary"};

void expect_effect(const SwipeTransition& transition, const ClickTransitionId& id,
                   const ViewPositionId& from, const ViewPositionId& to) {
    const auto* shift = std::get_if<ShiftView>(&transition.effect);
    expect(transition.id == id && transition.source_state == source &&
           shift && shift->from == from && shift->to == to && transition.path.travel_100ns == 2'000'000,
           "HUD transition must identify the source, its direction and the 200 ms path.");
}

void hud_swipe_offerings() {
    const auto left = hud_covenant_swipes(source, 1920, 1080, Alignment::LeftAligned);
    expect(left.size() == 1, "Left alignment must only offer to_end.");
    expect_effect(left.front(), "hud.covenants.to_end", "left_aligned", "right_aligned");
    const auto right = hud_covenant_swipes(source, 1920, 1080, Alignment::RightAligned);
    expect(right.size() == 1, "Right alignment must only offer to_start.");
    expect_effect(right.front(), "hud.covenants.to_start", "right_aligned", "left_aligned");
    const auto between = hud_covenant_swipes(source, 1920, 1080, Alignment::Between);
    expect(between.size() == 2, "An intermediate view must offer both directions.");
    expect_effect(between[0], "hud.covenants.to_end", "between", "right_aligned");
    expect_effect(between[1], "hud.covenants.to_start", "between", "left_aligned");
    expect(hud_covenant_swipes(source, 1920, 1080, Alignment::Fits).empty() &&
           hud_covenant_swipes(source, 1920, 1080, std::nullopt).empty() &&
           hud_covenant_swipes({}, 1920, 1080, Alignment::Between).empty(),
           "A fitting bar, an unknown view or an empty state ID must offer no transitions.");
}

void hud_swipe_geometry() {
    struct Layout {
        int width, height;
        ClientPoint left, right;
        ClientRect safe;
    };
    const Layout layouts[]{
        {1920, 1080, {550, 132}, {1370, 132}, {530, 94, 1390, 170}},
        {2560, 1440, {733, 176}, {1827, 176}, {707, 126, 1853, 226}},
        {1920, 1200, {550, 132}, {1370, 132}, {530, 94, 1390, 170}},
        {1440, 1080, {413, 99}, {1028, 99}, {398, 71, 1042, 127}},
    };
    for (const auto& layout : layouts) {
        const auto transitions = hud_covenant_swipes(source, layout.width, layout.height, Alignment::Between);
        expect(transitions.size() == 2, "Each supported layout must retain both directions.");
        expect(transitions[0].path.start == layout.right && transitions[0].path.end == layout.left &&
               transitions[1].path.start == layout.left && transitions[1].path.end == layout.right,
               "HUD paths must scale from the reference coordinates with top docking.");
        for (const auto& transition : transitions) {
            const auto& safe = transition.safe_region;
            expect(safe.left == layout.safe.left && safe.top == layout.safe.top &&
                   safe.right == layout.safe.right && safe.bottom == layout.safe.bottom,
                   "The safe rectangle must be scaled and rounded inward.");
            const auto contains = [&](ClientPoint point) {
                return point.x >= safe.left && point.x < safe.right && point.y >= safe.top && point.y < safe.bottom;
            };
            expect(contains(transition.path.start) && contains(transition.path.end),
                   "The half-open safe rectangle must contain both endpoints.");
        }
    }
    expect(hud_covenant_swipes(source, 1921, 1080, Alignment::Between).empty() &&
           hud_covenant_swipes(source, 1440, 1081, Alignment::Between).empty() &&
           hud_covenant_swipes(source, 1439, 900, Alignment::Between).empty(),
           "Layouts outside the aspect or scale limits must offer no transitions.");
}

class ValidationClock final : public ClickClock {
public:
    ClickMonotonicTime now_100ns() const override { return 10'000'000; }
};

class ValidationAuthority final : public ClickResumeAuthority {
public:
    bool authorize_operator_resume(const ClickRequestId&, const ClickAuthorizationId&, std::string&) override {
        return false;
    }
};

class ValidationInput final : public ClickInput, public SwipeInput {
public:
    int presses = 0;

    Window inspect_target(const Window& window) override { return window; }
    InputReport press(const ClickSubmission&) noexcept override { return {InputOutcome::applied, {}}; }
    InputReport release(const ClickSubmission&) noexcept override { return {InputOutcome::applied, {}}; }
    ClickMonotonicTime step_100ns() const noexcept override { return 100'000; }
    InputReport press(const SwipeSubmission&) noexcept override {
        ++presses;
        return {InputOutcome::not_applied, "offline_validation"};
    }
    InputReport move(const SwipeSubmission&, ClientPoint) noexcept override {
        return {InputOutcome::not_applied, {}};
    }
    InputReport release(const SwipeSubmission&) noexcept override { return {InputOutcome::not_applied, {}}; }
    SwipeWait wait_until(ClickMonotonicTime, const std::atomic_bool&) noexcept override { return SwipeWait::failed; }
};

void hud_swipes_pass_workflow_validation() {
    const auto window = fixture_window(2560, 1440);
    const ConfirmedClickState state{source, 7, window, {}, {},
        hud_covenant_swipes(source, window.width, window.height, Alignment::Between), ViewPositionId{"between"}};
    expect(state.swipe_transitions.size() == 2, "Both generated swipes must be available for validation.");
    for (const auto& transition : state.swipe_transitions) {
        ValidationClock clock;
        ValidationInput input;
        ValidationAuthority authority;
        std::atomic_bool stop{false};
        ClickWorkflow workflow{input, input, stop, clock, authority};
        expect(workflow.observe({"seed", state, clock.now_100ns() - 1, false}).accepted,
               "The workflow must accept the fixture state.");
        const auto result = workflow.swipe({"drag", window, state.id, state.version, transition.id});
        expect(input.presses == 1 && result.code == "swipe_press_failed" && !result.submitted,
               "The generated swipe must pass validation and reach the offline adapter.");
    }
}
}

void run_hud_swipes_tests() {
    hud_swipe_offerings();
    hud_swipe_geometry();
    hud_swipes_pass_workflow_validation();
}
}
