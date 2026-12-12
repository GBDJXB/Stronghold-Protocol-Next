#include "stronghold/native_input.hpp"

#include <windows.h>

#include <algorithm>
#include <limits>

namespace stronghold {
namespace {

BOOL CALLBACK collect_monitor_bounds(HMONITOR monitor, HDC, LPRECT, LPARAM data) noexcept {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info))
        return FALSE;

    auto& bounds = *reinterpret_cast<std::optional<RECT>*>(data);
    const auto& rect = info.rcMonitor;
    if (!bounds) {
        bounds = rect;
    } else {
        bounds->left = std::min(bounds->left, rect.left);
        bounds->top = std::min(bounds->top, rect.top);
        bounds->right = std::max(bounds->right, rect.right);
        bounds->bottom = std::max(bounds->bottom, rect.bottom);
    }
    return TRUE;
}

class Win32MouseOs final : public MouseOs {
public:
    Win32MouseOs()
        : timer_(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_ALL_ACCESS)) {
        if (!timer_)
            throw Error("timer_unavailable", "Could not create a high-resolution waitable timer.");
    }

    Win32MouseOs(const Win32MouseOs&) = delete;
    Win32MouseOs& operator=(const Win32MouseOs&) = delete;

    ~Win32MouseOs() override {
        CloseHandle(timer_);
    }

    Window inspect_window(std::uint64_t hwnd) override {
        return stronghold::inspect_window(hwnd);
    }

    std::uint64_t foreground_window() override {
        return reinterpret_cast<std::uint64_t>(GetForegroundWindow());
    }

    std::optional<ScreenPoint> cursor_position() override {
        POINT point{};
        if (!GetCursorPos(&point))
            return std::nullopt;
        return ScreenPoint{point.x, point.y};
    }

    bool left_button_down() override {
        return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    }

    bool buttons_swapped() override {
        return GetSystemMetrics(SM_SWAPBUTTON) != 0;
    }

    std::optional<VirtualDesktop> virtual_desktop() override {
        std::optional<RECT> bounds;
        if (!EnumDisplayMonitors(nullptr, nullptr, collect_monitor_bounds, reinterpret_cast<LPARAM>(&bounds)) ||
            !bounds)
            return std::nullopt;

        const auto width = static_cast<std::int64_t>(bounds->right) - bounds->left;
        const auto height = static_cast<std::int64_t>(bounds->bottom) - bounds->top;
        if (width <= 0 || height <= 0 ||
            width > std::numeric_limits<std::int32_t>::max() ||
            height > std::numeric_limits<std::int32_t>::max())
            return std::nullopt;

        return VirtualDesktop{bounds->left, bounds->top, static_cast<std::int32_t>(width),
                              static_cast<std::int32_t>(height)};
    }

    unsigned move_to(NormalizedPoint point) override {
        return insert_mouse_event(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK, point);
    }

    unsigned left_down() override {
        return insert_mouse_event(MOUSEEVENTF_LEFTDOWN);
    }

    unsigned left_up() override {
        return insert_mouse_event(MOUSEEVENTF_LEFTUP);
    }

    bool sleep_for(ClickMonotonicTime duration_100ns) override {
        constexpr auto max_duration = static_cast<ClickMonotonicTime>(std::numeric_limits<LONGLONG>::max());
        if (duration_100ns == 0 || duration_100ns > max_duration)
            return false;
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(duration_100ns);
        if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE))
            return false;
        return WaitForSingleObject(timer_, INFINITE) == WAIT_OBJECT_0;
    }

private:
    static unsigned insert_mouse_event(DWORD flags, NormalizedPoint point = {}) {
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = point.x;
        input.mi.dy = point.y;
        input.mi.dwFlags = flags;
        return SendInput(1, &input, sizeof(input));
    }

    const HANDLE timer_;
};

} // namespace

std::unique_ptr<MouseOs> make_win32_mouse_os() {
    initialize_dpi();
    return std::make_unique<Win32MouseOs>();
}

} // namespace stronghold
