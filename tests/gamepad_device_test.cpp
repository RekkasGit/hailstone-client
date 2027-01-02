#include <doctest/doctest.h>

#include <SDL3/SDL.h>

#include "platform/window.h"

namespace {
using namespace hailstone::platform;

struct Motors {
    Uint16 low = 0, high = 0;
    bool accept = true;

    static bool SDLCALL pulse(void* data, Uint16 lo, Uint16 hi) {
        auto& motors = *static_cast<Motors*>(data);
        if (!motors.accept) return false;
        motors.low = lo;
        motors.high = hi;
        return true;
    }
};

WindowDesc dummy_window() {
    // SDL's dummy video driver gives a shown window focus and takes it away on hide.
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    REQUIRE(SDL_SetHintWithPriority(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0xffff/0x0001", SDL_HINT_OVERRIDE));
    WindowDesc desc;
    desc.hidden = true;
    desc.surface = WindowSurface::Native;
    return desc;
}

SDL_JoystickID attach_pad(Window& window, Motors* motors) {
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.name = "Virtual feedback test";
    desc.vendor_id = 0xffff;
    desc.product_id = 1;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.userdata = motors;
    if (motors) desc.Rumble = Motors::pulse;
    const auto id = SDL_AttachVirtualJoystick(&desc);
    REQUIRE(id != 0);
    REQUIRE(window.poll_events());
    REQUIRE(SDL_GetGamepadID(window.sdl_gamepad()) == id);
    REQUIRE(window.input().pad.connected);
    return id;
}

TEST_CASE("Gamepad device: pulses need focus and a positive duration, stops only affect our own pulse") {
    Motors motors;
    {
        Window window(dummy_window());
        const auto id = attach_pad(window, &motors);
        REQUIRE(window.input().pad.rumble_supported);
        CHECK_FALSE(window.rumble_gamepad(1, 1, 5000));
        CHECK(motors.low == 0);
        REQUIRE(SDL_ShowWindow(window.sdl_window()));
        REQUIRE(window.poll_events());
        REQUIRE(window.input().focused);
        REQUIRE(SDL_GetGamepadID(window.sdl_gamepad()) == id);
        REQUIRE(window.rumble_gamepad(2, 0.5f, 5000));
        CHECK(motors.low == 65535);
        CHECK(motors.high == 32767);
        CHECK(window.rumble_gamepad(1, 1, 0));
        CHECK(motors.low == 0);
        CHECK(motors.high == 0);

        motors.accept = false;
        CHECK_FALSE(window.rumble_gamepad(1, 1, 5000));
        motors.accept = true;
        REQUIRE(window.rumble_gamepad(0, 1, 5000));
        REQUIRE(SDL_HideWindow(window.sdl_window()));
        REQUIRE(window.poll_events());
        CHECK(motors.high == 0);

        // Another user of the SDL pad can start its own effect while this window is in the background.
        REQUIRE(SDL_GetGamepadID(window.sdl_gamepad()) == id);
        REQUIRE(SDL_RumbleGamepad(window.sdl_gamepad(), 123, 456, 5000));
        REQUIRE(window.poll_events());
        window.rumble_gamepad(0, 0, 0);
        CHECK(motors.low == 123);
        CHECK(motors.high == 456);

        REQUIRE(SDL_ShowWindow(window.sdl_window()));
        REQUIRE(window.poll_events());
        REQUIRE(SDL_GetGamepadID(window.sdl_gamepad()) == id);
        REQUIRE(window.rumble_gamepad(1, 0, 5000));
        CHECK(motors.low == 65535);
    }
    CHECK(motors.low == 0);
}

TEST_CASE("Gamepad device: rumble follows the selected input pad across hot-plug and Steam Input changes") {
    Motors motors;
    Window window(dummy_window());
    REQUIRE(SDL_ShowWindow(window.sdl_window()));
    const auto first = attach_pad(window, &motors);
    const auto& pad = window.input().pad;
    const auto original = pad.generation;
    REQUIRE(original != 0);
    REQUIRE(window.rumble_gamepad(1, 1, 5000));
    // Hold a second reference so SDL's automatic stop on last close cannot hide a missed stop on replacement.
    SDL_Gamepad* held = SDL_OpenGamepad(first);
    REQUIRE(held);
    const auto second = attach_pad(window, nullptr);
    CHECK(motors.low == 0);
    CHECK(motors.high == 0);
    SDL_CloseGamepad(held);
    CHECK(pad.generation > original);
    CHECK_FALSE(pad.rumble_supported);
    CHECK_FALSE(window.rumble_gamepad(1, 1, 5000));

    const auto replacement = pad.generation;
    REQUIRE(SDL_DetachVirtualJoystick(second));
    REQUIRE(window.poll_events());
    REQUIRE(SDL_GetGamepadID(window.sdl_gamepad()) == first);
    CHECK(pad.generation > replacement);
    CHECK(pad.rumble_supported);
    REQUIRE(window.rumble_gamepad(1, 1, 5000));
    const auto restored = pad.generation;
    SDL_Event change{};
    change.type = SDL_EVENT_GAMEPAD_STEAM_HANDLE_UPDATED;
    change.gdevice.which = first;
    REQUIRE(SDL_PushEvent(&change));
    REQUIRE(window.poll_events());
    CHECK(pad.generation > restored);
    CHECK(motors.low == 0);
    CHECK(motors.high == 0);
    const auto before_removal = pad.generation;
    REQUIRE(SDL_DetachVirtualJoystick(first));
    REQUIRE(window.poll_events());
    CHECK(pad.generation > before_removal);
    CHECK_FALSE(pad.connected);
    CHECK_FALSE(pad.rumble_supported);
}

TEST_CASE("Gamepad device: PlayStation and Xbox labels update when SDL remaps the open pad") {
    Window window(dummy_window());
    const auto id = attach_pad(window, nullptr);
    const auto& pad = window.input().pad;
    const auto generation = pad.generation;
    REQUIRE(SDL_SetGamepadMapping(id, "*,*,a:b0,type:ps4,"));
    REQUIRE(window.poll_events());
    CHECK(pad.type == PadType::PlayStation);
    REQUIRE(SDL_SetGamepadMapping(id, "*,*,a:b0,type:xboxone,"));
    REQUIRE(window.poll_events());
    CHECK(pad.type == PadType::Xbox);
    REQUIRE(SDL_SetGamepadMapping(id, "*,*,a:b0,type:ps5,"));
    REQUIRE(window.poll_events());
    CHECK(pad.type == PadType::PlayStation);
    REQUIRE(SDL_SetGamepadMapping(id, "*,*,a:b0,type:standard,face:sony,"));
    REQUIRE(window.poll_events());
    CHECK(pad.type == PadType::PlayStation);
    CHECK(pad.generation == generation);
}
} // namespace
