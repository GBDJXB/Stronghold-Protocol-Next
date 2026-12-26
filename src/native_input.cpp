#include "stronghold/native_input.hpp"

#include <algorithm>
#include <utility>

namespace stronghold {
namespace {

std::optional<std::int32_t> normalize_axis(std::int32_t point, std::int32_t origin,
                                           std::int32_t extent) {
    const auto offset = static_cast<std::int64_t>(point) - origin;
    if (extent < 1 || extent > 32767 || offset < 0 || offset >= extent)
        return std::nullopt;
    return static_cast<std::int32_t>((offset * 65536 + extent - 1) / extent);
}

bool cursor_near(ScreenPoint actual, ScreenPoint expected) {
    const auto dx = static_cast<std::int64_t>(actual.x) - expected.x;
    const auto dy = static_cast<std::int64_t>(actual.y) - expected.y;
    return dx >= -kCursorTolerancePx && dx <= kCursorTolerancePx &&
           dy >= -kCursorTolerancePx && dy <= kCursorTolerancePx;
}

template <class Insert>
InputReport insert_event(Insert insert) noexcept {
    try {
        const auto inserted = insert();
        if (inserted == 1)
            return {InputOutcome::applied, {}};
        if (inserted == 0)
            return {InputOutcome::not_applied, "input_not_inserted"};
    } catch (...) {}
    return {InputOutcome::unknown, "os_failure"};
}

} // namespace

std::optional<NormalizedPoint> normalize_to_virtual_desktop(ScreenPoint point,
                                                            const VirtualDesktop& desktop) {
    const auto x = normalize_axis(point.x, desktop.left, desktop.width);
    const auto y = normalize_axis(point.y, desktop.top, desktop.height);
    if (!x || !y)
        return std::nullopt;
    return NormalizedPoint{*x, *y};
}

ClickMonotonicTime MonotonicClickClock::now_100ns() const {
    return static_cast<ClickMonotonicTime>(monotonic_100ns());
}

SendInputAdapter::SendInputAdapter(MouseOs& os, const ClickClock& clock,
                                   const std::atomic_bool& emergency_stop)
    : os_(os), clock_(clock), emergency_stop_(emergency_stop) {}

Window SendInputAdapter::inspect_target(const Window& expected) {
    return os_.inspect_window(expected.hwnd);
}

InputReport SendInputAdapter::check_target(const Window& expected) {
    try {
        const auto current = os_.inspect_window(expected.hwnd);
        if (!same_source(expected, current) || !is_game_window(current))
            return {InputOutcome::not_applied, "window_changed"};
        require_usable(current);
    } catch (...) {
        return {InputOutcome::not_applied, "window_changed"};
    }

    if (os_.foreground_window() != expected.hwnd)
        return {InputOutcome::not_applied, "focus_lost"};
    return {InputOutcome::applied, {}};
}

InputReport SendInputAdapter::check_press_target(const Window& expected) {
    const auto target = check_target(expected);
    if (target.outcome != InputOutcome::applied)
        return target;
    if (os_.left_button_down())
        return {InputOutcome::not_applied, "button_already_down"};
    if (os_.buttons_swapped())
        return {InputOutcome::not_applied, "buttons_swapped"};
    return {InputOutcome::applied, {}};
}

InputReport SendInputAdapter::normalize_client_point(const Window& window, ClientPoint point,
                                                    ScreenPoint& screen, NormalizedPoint& normalized) {
    const auto desktop = os_.virtual_desktop();
    if (!desktop)
        return {InputOutcome::not_applied, "desktop_unavailable"};

    const auto x = static_cast<std::int64_t>(window.left) + point.x;
    const auto y = static_cast<std::int64_t>(window.top) + point.y;
    if (!std::in_range<std::int32_t>(x) || !std::in_range<std::int32_t>(y))
        return {InputOutcome::not_applied, "point_outside_desktop"};

    screen = {static_cast<std::int32_t>(x), static_cast<std::int32_t>(y)};
    const auto result = normalize_to_virtual_desktop(screen, *desktop);
    if (!result)
        return {InputOutcome::not_applied, "point_outside_desktop"};
    normalized = *result;
    return {InputOutcome::applied, {}};
}

InputReport SendInputAdapter::move_and_settle(const Window& window, ClientPoint point,
                                               ScreenPoint& screen) noexcept {
    try {
        const auto target = check_press_target(window);
        if (target.outcome != InputOutcome::applied)
            return target;

        NormalizedPoint normalized;
        const auto conversion = normalize_client_point(window, point, screen, normalized);
        if (conversion.outcome != InputOutcome::applied)
            return conversion;

        if (emergency_stop_.load())
            return {InputOutcome::not_applied, "emergency_stop"};
        const auto position = insert_event([&] { return os_.move_to(normalized); });
        if (position.outcome != InputOutcome::applied)
            return {InputOutcome::not_applied, position.code};

        const auto settle_start = clock_.now_100ns();
        for (;;) {
            if (emergency_stop_.load())
                return {InputOutcome::not_applied, "emergency_stop"};
            const auto cursor = os_.cursor_position();
            if (!cursor)
                return {InputOutcome::not_applied, "cursor_unavailable"};
            if (*cursor == screen)
                break;
            if (clock_.now_100ns() - settle_start >= kCursorSettleTimeout100ns)
                return {InputOutcome::not_applied, "cursor_not_settled"};
            if (!os_.sleep_for(kStopPollInterval100ns))
                return {InputOutcome::not_applied, "os_failure"};
        }

        return {InputOutcome::applied, {}};
    } catch (...) {
        return {InputOutcome::not_applied, "os_failure"};
    }
}

InputReport SendInputAdapter::hover(const Window& window, ClientPoint point) noexcept {
    ScreenPoint screen;
    return move_and_settle(window, point, screen);
}

InputReport SendInputAdapter::press_at(const Window& window, ClientPoint point, ClickMonotonicTime press_by) noexcept {
    ScreenPoint screen;
    const auto position = move_and_settle(window, point, screen);
    if (position.outcome != InputOutcome::applied)
        return position;

    try {
        const auto settled_target = check_press_target(window);
        if (settled_target.outcome != InputOutcome::applied)
            return settled_target;
        if (clock_.now_100ns() > press_by)
            return {InputOutcome::not_applied, "press_expired"};
        if (emergency_stop_.load())
            return {InputOutcome::not_applied, "emergency_stop"};
        const auto down = insert_event([&] { return os_.left_down(); });
        if (down.outcome == InputOutcome::applied)
            last_delivered_ = screen;
        return down;
    } catch (...) {
        return {InputOutcome::not_applied, "os_failure"};
    }
}

InputReport SendInputAdapter::press(const SwipeSubmission& submission) noexcept {
    return press_at(submission.window, submission.transition.path.start, submission.press_by_100ns);
}

InputReport SendInputAdapter::move(const SwipeSubmission& submission, ClientPoint point) noexcept {
    try {
        const auto target = check_target(submission.window);
        if (target.outcome != InputOutcome::applied)
            return target;

        if (!last_delivered_)
            return {InputOutcome::not_applied, "pointer_conflict"};
        const auto cursor = os_.cursor_position();
        if (!cursor)
            return {InputOutcome::not_applied, "cursor_unavailable"};
        if (!cursor_near(*cursor, *last_delivered_))
            return {InputOutcome::not_applied, "pointer_conflict"};

        ScreenPoint screen;
        NormalizedPoint normalized;
        const auto conversion = normalize_client_point(submission.window, point, screen, normalized);
        if (conversion.outcome != InputOutcome::applied)
            return conversion;

        if (emergency_stop_.load())
            return {InputOutcome::not_applied, "emergency_stop"};
        const auto moved = insert_event([&] { return os_.move_to(normalized); });
        if (moved.outcome == InputOutcome::applied)
            last_delivered_ = screen;
        return moved;
    } catch (...) {
        return {InputOutcome::not_applied, "os_failure"};
    }
}

InputReport SendInputAdapter::release_button() noexcept {
    const auto up = insert_event([&] { return os_.left_up(); });
    last_delivered_.reset();
    return up;
}

InputReport SendInputAdapter::release(const SwipeSubmission&) noexcept {
    return release_button();
}

InputReport SendInputAdapter::press(const ClickSubmission& submission) noexcept {
    return press_at(submission.window, submission.point, std::numeric_limits<ClickMonotonicTime>::max());
}

InputReport SendInputAdapter::release(const ClickSubmission&) noexcept {
    return release_button();
}

ClickMonotonicTime SendInputAdapter::step_100ns() const noexcept {
    return kSendInputStep100ns;
}

SwipeWait SendInputAdapter::wait_until(ClickMonotonicTime deadline_100ns,
                                      const std::atomic_bool& stop) noexcept {
    try {
        for (;;) {
            if (stop.load())
                return SwipeWait::stopped;
            const auto now = clock_.now_100ns();
            if (now >= deadline_100ns)
                return SwipeWait::reached;
            if (!os_.sleep_for(std::min(deadline_100ns - now, kStopPollInterval100ns)))
                return SwipeWait::failed;
        }
    } catch (...) {
        return SwipeWait::failed;
    }
}

} // namespace stronghold
