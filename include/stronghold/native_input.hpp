#pragma once

#include "stronghold/click.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

namespace stronghold {

// ClickClock on monotonic_100ns(), the QPC domain of captured frame timestamps.
class MonotonicClickClock final : public ClickClock {
public:
    ClickMonotonicTime now_100ns() const override;
};

// Physical screen pixels, as GetCursorPos reports them to a per-monitor-v2 aware thread.
struct ScreenPoint {
    std::int32_t x = 0;
    std::int32_t y = 0;

    bool operator==(const ScreenPoint&) const = default;
};

// Bounding rectangle of all monitors in physical pixels; the origin may be negative.
struct VirtualDesktop {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

// MOUSEINPUT dx/dy in 0..65535 for MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK.
struct NormalizedPoint {
    std::int32_t x = 0;
    std::int32_t y = 0;

    bool operator==(const NormalizedPoint&) const = default;
};

// Per axis, with p the offset from the desktop origin and n the desktop extent:
// ceil(p * 65536 / n). Both floor(v * n / 65536) and
// round(v * n / 65536) map the result back to p while n < 32768. Returns nullopt when the
// point lies outside the desktop or an extent is not in [1, 32767].
std::optional<NormalizedPoint> normalize_to_virtual_desktop(ScreenPoint point,
                                                            const VirtualDesktop& desktop);

// Any member may throw.
class MouseOs {
public:
    virtual ~MouseOs() = default;
    virtual Window inspect_window(std::uint64_t hwnd) = 0;
    virtual std::uint64_t foreground_window() = 0;
    virtual std::optional<ScreenPoint> cursor_position() = 0;
    // State of the physical left button.
    virtual bool left_button_down() = 0;
    virtual bool buttons_swapped() = 0;
    virtual std::optional<VirtualDesktop> virtual_desktop() = 0;
    // Each method inserts exactly one mouse event and returns the inserted count (SendInput's result).
    virtual unsigned move_to(NormalizedPoint point) = 0;
    virtual unsigned left_down() = 0;
    virtual unsigned left_up() = 0;
    // Blocks for about duration_100ns; false on failure.
    virtual bool sleep_for(ClickMonotonicTime duration_100ns) = 0;
};

// Requires per-monitor-v2 DPI awareness and Windows 10 1803 or later; throws Error otherwise.
std::unique_ptr<MouseOs> make_win32_mouse_os();

inline constexpr ClickMonotonicTime kSendInputStep100ns = 10 * k100nsPerMs;
inline constexpr ClickMonotonicTime kCursorSettleTimeout100ns = 50 * k100nsPerMs;
inline constexpr ClickMonotonicTime kStopPollInterval100ns = 1 * k100nsPerMs;
inline constexpr std::int32_t kCursorTolerancePx = 2;

// Foreground SendInput adapter for ClickWorkflow; docs/swipe-tool.md 前台 SendInput.
// One workflow drives it, so at most one gesture is active at a time.
class SendInputAdapter final : public ClickInput, public SwipeInput {
public:
    SendInputAdapter(MouseOs& os, const ClickClock& clock, const std::atomic_bool& emergency_stop);

    // Moves the pointer onto the point and waits until it arrives. Presses nothing.
    InputReport hover(const Window& window, ClientPoint point) noexcept;

    Window inspect_target(const Window& expected) override;
    InputReport press(const ClickSubmission& submission) noexcept override;
    InputReport release(const ClickSubmission& submission) noexcept override;

    ClickMonotonicTime step_100ns() const noexcept override;
    InputReport press(const SwipeSubmission& submission) noexcept override;
    InputReport move(const SwipeSubmission& submission, ClientPoint point) noexcept override;
    InputReport release(const SwipeSubmission& submission) noexcept override;
    SwipeWait wait_until(ClickMonotonicTime deadline_100ns,
                         const std::atomic_bool& stop) noexcept override;

private:
    InputReport check_target(const Window& expected);
    InputReport check_press_target(const Window& expected);
    InputReport normalize_client_point(const Window& window, ClientPoint point,
                                       ScreenPoint& screen, NormalizedPoint& normalized);
    InputReport move_and_settle(const Window& window, ClientPoint point, ScreenPoint& screen) noexcept;
    InputReport press_at(const Window& window, ClientPoint point, ClickMonotonicTime press_by) noexcept;
    InputReport release_button() noexcept;

    MouseOs& os_;
    const ClickClock& clock_;
    const std::atomic_bool& emergency_stop_;
    std::optional<ScreenPoint> last_delivered_;
};

} // namespace stronghold
