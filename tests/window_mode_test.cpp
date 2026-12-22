// The window's modes (platform/window.h): when Fullscreen takes the desktop's mode instead of naming one, and
// which mode a window over the whole screen is in.
#include <doctest/doctest.h>

#include "platform/window.h"

using hailstone::platform::DisplayMode;
using hailstone::platform::fullscreen_at_desktop_mode;
using hailstone::platform::window_mode_of;
using hailstone::platform::WindowMode;

TEST_CASE("Window mode: Fullscreen without a size takes a scaled Wayland desktop's own mode") {
    CHECK(fullscreen_at_desktop_mode("wayland", 1.75f, {}));
    CHECK(fullscreen_at_desktop_mode("wayland", 2.0f, {}));
    CHECK_FALSE(fullscreen_at_desktop_mode("wayland", 1.0f, {})); // not scaled: naming its mode gives every pixel
}

TEST_CASE("Window mode: Fullscreen at a chosen size names a mode on a scaled Wayland desktop") {
    CHECK_FALSE(fullscreen_at_desktop_mode("wayland", 1.75f, DisplayMode{2560, 1440, 0.0f}));
    CHECK_FALSE(fullscreen_at_desktop_mode("wayland", 1.75f, DisplayMode{3840, 2160, 60.0f}));
    CHECK(fullscreen_at_desktop_mode("wayland", 1.75f, DisplayMode{2560, 0, 0.0f})); // half a size is none
}

TEST_CASE("Window mode: Fullscreen names the desktop's mode on other systems") {
    for (const char* driver : {"x11", "windows", "cocoa", ""}) {
        CAPTURE(driver);
        CHECK_FALSE(fullscreen_at_desktop_mode(driver, 1.0f, {}));
        CHECK_FALSE(fullscreen_at_desktop_mode(driver, 2.0f, {}));
    }
}

TEST_CASE("Window mode: Fullscreen without a mode of its own is told from Borderless by what was asked") {
    CHECK(window_mode_of(true, false, true) == WindowMode::Fullscreen);
    CHECK(window_mode_of(true, false, false) == WindowMode::Borderless);
    CHECK(window_mode_of(true, true, false) == WindowMode::Fullscreen);
    CHECK(window_mode_of(false, false, true) == WindowMode::Windowed);
    CHECK(window_mode_of(false, true, false) == WindowMode::Windowed); // SDL keeps a mode's name in a window
}
