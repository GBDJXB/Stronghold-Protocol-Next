#pragma once

#include "internal.hpp"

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

} // namespace stronghold::test_support
