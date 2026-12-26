#pragma once

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace stronghold::test_support {

inline int checks = 0;

inline void expect(bool condition, const char* message) {
    ++checks;
    if (!condition)
        throw Error("test_failed", message);
}

template <class Action>
void expect_error(const std::string& code, Action action) {
    try {
        action();
    } catch (const Error& error) {
        expect(error.code == code, "Unexpected error classification.");
        return;
    }
    throw Error("test_failed", "Expected failure was accepted.");
}

inline Window fixture_window(int width = 160, int height = 90) {
    Window window;
    window.hwnd = 123;
    window.pid = 456;
    window.process_created = 133000000000000000;
    window.executable = "C:\\测试\\Arknights.exe";
    window.title = "明日方舟";
    window.class_name = "UnityWndClass";
    window.left = -5;
    window.top = 20;
    window.width = width;
    window.height = height;
    window.visible = true;
    window.foreground = false;
    window.partly_offscreen = false;
    window.identity_verified = true;
    window.opacity = "opaque";
    window.visibility = "clear";
    return window;
}

inline Capture synthetic_covenant_capture(double shift, int strip_change, int first_center,
                                          std::int64_t source_time = 0) {
    Capture capture;
    capture.window = fixture_window(1920, 1080);
    auto& frame = capture.frame;
    frame = {1920, 1080, std::vector<std::uint8_t>(1920 * 1080 * 3, 40), source_time};
    for (int y = 16; y < 64; ++y)
        for (int x = 700; x < 1240; ++x)
            frame.rgb[(y * frame.width + x) * 3 + 1] += static_cast<std::uint8_t>(strip_change);

    for (int slot = 0; first_center && slot < 8; ++slot) {
        const double center = first_center + slot * 120 + shift;
        for (int y = 94; y < 170; ++y) {
            for (int x = std::max(515, static_cast<int>(center) - 38);
                 x <= std::min(1404, static_cast<int>(center) + 38); ++x) {
                const auto distance = std::hypot(x + .5 - center, y + .5 - 132);
                std::array<std::uint8_t, 3> color;
                if (distance <= 30) color = {45, 50, 49};
                else if (distance <= 33) color = {40, 60, 55};
                else if (distance <= 38) color = {0, 255, 195};
                else continue;
                std::copy(color.begin(), color.end(), frame.rgb.begin() + (y * frame.width + x) * 3);
            }
        }
    }
    return capture;
}

} // namespace stronghold::test_support
