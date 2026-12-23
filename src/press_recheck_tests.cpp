#include "stronghold/press_recheck.hpp"

#include "stronghold/covenant_bar_detection.hpp"
#include "stronghold/recognition.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <map>
#include <sstream>
#include <windows.h>

namespace stronghold {
namespace {

using test_support::expect;
using test_support::fixture_window;

constexpr std::int64_t kNow = 20'000'000;
constexpr std::int64_t kLatest = 16'000'000;
constexpr std::int64_t kConfirmed = 10'000'000;

Capture synthetic_capture(double shift = 0, int strip_change = 0, int first_center = 570) {
    Capture capture;
    capture.window = fixture_window(1920, 1080);
    auto& frame = capture.frame;
    frame = {1920, 1080, std::vector<std::uint8_t>(1920 * 1080 * 3, 40), kLatest};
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

} // namespace

void run_press_recheck_tests() {
    auto confirmed = synthetic_capture(-1);
    confirmed.frame.source_time_100ns = kConfirmed;
    auto latest = confirmed;
    latest.frame.source_time_100ns = kLatest;

    const auto recheck = [&] { return recheck_before_press(confirmed, latest, kNow); };
    auto result = recheck();
    expect(result.outcome == RecheckOutcome::Passed && result.age_ms == 400 && result.strip_difference == 0,
           "Identical frames must pass with zero strip difference.");

    ++latest.window.hwnd;
    latest.frame.source_time_100ns = 0;
    expect(recheck().outcome == RecheckOutcome::SourceChanged, "Source change must precede stale detection.");
    latest.window = confirmed.window;
    latest.frame.source_time_100ns = kLatest;
    --latest.frame.width;
    expect(recheck().outcome == RecheckOutcome::SourceChanged, "Latest frame must match its window size.");
    latest.frame.width = confirmed.frame.width;
    --confirmed.frame.height;
    expect(recheck().outcome == RecheckOutcome::SourceChanged, "Confirmed frame must match its window size.");
    confirmed.frame.height = latest.frame.height;

    constexpr std::int64_t age_limit = 8'000'000;
    for (const auto age : {age_limit - 1, age_limit, age_limit + 1}) {
        latest.frame.source_time_100ns = kNow - age;
        result = recheck();
        expect(result.outcome == (age > age_limit ? RecheckOutcome::Stale : RecheckOutcome::Passed) &&
                   result.age_ms == static_cast<double>(age) / 10'000,
               "Freshness must use an inclusive 800 ms limit.");
    }
    for (const auto timestamp : {std::int64_t{-1}, std::int64_t{0}, kNow + 1, kConfirmed - 1, kConfirmed}) {
        latest.frame.source_time_100ns = timestamp;
        result = recheck();
        expect(result.outcome == RecheckOutcome::Stale && !result.strip_difference &&
                   result.age_ms.has_value() == (timestamp > 0 && timestamp <= kNow),
               "Invalid or non-increasing source time must be stale.");
    }

    const auto original_bar = observe_covenant_bar(confirmed.frame);
    for (const double shift : {-.5, 1.0}) {
        latest = synthetic_capture(shift);
        const auto bar = observe_covenant_bar(latest.frame);
        expect(original_bar.alignment && bar.alignment == original_bar.alignment &&
                   original_bar.lattice_x && bar.lattice_x,
               "Shift fixtures must retain the same detected alignment.");
        const auto difference = std::abs(*bar.lattice_x - *original_bar.lattice_x);
        const bool inside = shift < 0;
        expect(inside ? difference > 0 && difference < 1 : difference > 1,
               "Detected shifts must bracket the lattice threshold.");
        expect(recheck().outcome == (inside ? RecheckOutcome::Passed : RecheckOutcome::BarChanged),
               "Detected lattice shift must be checked even when alignment matches.");
    }

    latest = synthetic_capture(0, 0, 510);
    expect(observe_covenant_bar(latest.frame).alignment == CovenantBarAlignment::RightAligned &&
               recheck().outcome == RecheckOutcome::BarChanged,
           "A change to a recognized right-aligned bar must be rejected.");
    latest = synthetic_capture(0, 0, 0);
    expect(recheck().outcome == RecheckOutcome::BarChanged, "Unreadable latest bar must be rejected.");
    latest.frame.source_time_100ns = kConfirmed;
    auto readable = confirmed;
    readable.frame.source_time_100ns = kLatest;
    expect(recheck_before_press(latest, readable, kNow).outcome == RecheckOutcome::BarChanged,
           "Unreadable confirmed bar must be rejected.");

    for (const int change : {9, 10, 11}) {
        latest = synthetic_capture(-1, change);
        result = recheck();
        expect(result.outcome == (change > 10 ? RecheckOutcome::StripChanged : RecheckOutcome::Passed) &&
                   result.strip_difference == change,
               "Strip must compare the maximum channel difference using an inclusive limit of 10.");
    }
    latest.frame.source_time_100ns = kNow - age_limit - 1;
    result = recheck();
    expect(result.outcome == RecheckOutcome::Stale && !result.strip_difference,
           "Stale must precede strip comparison.");
}

void run_press_recheck_package_tests() {
    wchar_t root[32768]{};
    const auto length = GetEnvironmentVariableW(L"STRONGHOLD_DEVELOPMENT_COVENANT_PACKAGES", root, 32768);
    if (!length) return;
    expect(length < 32768, "Covenant development package path is too long.");

    const std::map<char, std::wstring> ids{
        {'A', L"0dd21601997e"}, {'B', L"65800d6cea37"}, {'C', L"d5011d7abf66"},
        {'D', L"2475f63fa267"}, {'E', L"7fd29d4cf742"}, {'F', L"a80d82953f4b"},
    };
    std::map<char, fs::path> packages;
    for (const auto& entry : fs::directory_iterator(fs::path(root))) {
        const auto directory = entry.path().filename().wstring();
        for (const auto& [package, id] : ids)
            if (entry.is_directory() && directory.ends_with(L"-" + id))
                packages[package] = entry.path();
    }
    expect(packages.size() == ids.size(), "Covenant development packages A-F are not all present.");

    struct Pair {
        char package;
        int first, second;
        bool passes;
    };
    constexpr Pair pairs[]{
        {'B', 1, 2, true}, {'B', 20, 21, true}, {'C', 1, 2, true}, {'C', 24, 25, true},
        {'D', 15, 16, true}, {'D', 24, 25, true}, {'D', 35, 36, true}, {'E', 21, 22, true},
        {'F', 22, 23, true}, {'F', 51, 52, true}, {'D', 3, 4, true},
        {'D', 5, 15, false}, {'B', 3, 20, false}, {'C', 8, 24, false}, {'D', 15, 24, false},
        {'F', 22, 35, false}, {'B', 3, 12, false},
        // The covenant panel in A 35 leaves both checked regions unchanged.
        {'A', 26, 35, true},
    };

    double max_strip_difference = 0;
    std::ostringstream failures;
    for (const auto& pair : pairs) {
        auto confirmed = load_arkocr_frame(packages.at(pair.package), pair.first).capture;
        auto latest = load_arkocr_frame(packages.at(pair.package), pair.second).capture;
        confirmed.window = latest.window = fixture_window(confirmed.frame.width, confirmed.frame.height);
        confirmed.frame.source_time_100ns = kConfirmed;
        latest.frame.source_time_100ns = kLatest;

        const auto result = recheck_before_press(confirmed, latest, kNow);
        const bool passed = result.outcome == RecheckOutcome::Passed;
        if (passed)
            max_strip_difference = std::max(max_strip_difference, *result.strip_difference);
        if (passed != pair.passes) {
            failures << "\n  " << pair.package << ' ' << pair.first << '-' << pair.second
                     << ": expected " << (pair.passes ? "passed" : "rejected")
                     << ", got " << name(result.outcome);
            if (result.strip_difference) failures << " (strip difference " << *result.strip_difference << ')';
        }
    }
    std::cout << "recognition: press recheck package pairs, largest passing strip difference "
              << max_strip_difference << '\n';
    const auto details = failures.str();
    const auto message = "Press recheck package expectations failed:" + details;
    expect(details.empty(), message.c_str());
}

} // namespace stronghold
