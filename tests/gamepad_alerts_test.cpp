#include <doctest/doctest.h>

#include <limits>
#include <vector>

#include "app/gamepad.h"
#include "core/config.h"

namespace {

using namespace hailstone;
using game::PadAlert;

struct Alerts {
    Config config;
    app::Gamepad pad{config, {}};
    platform::GamepadState device;
    game::PadAlertSnapshot frame;
    std::vector<game::PadPulse> pulses;
    bool accept = true;

    Alerts() {
        device.connected = device.rumble_supported = true;
        pad.set_state(&device);
        pad.set_rumble([this](float low, float high, int ms) {
            pulses.push_back({low, high, ms});
            return accept;
        });
        frame.ready = true;
        frame.health = frame.mana = 100;
    }
    void tick(std::uint64_t ms, bool focused = true) {
        pad.update_alerts(frame, focused, ms);
        frame.events.reset();
    }
    void signal(PadAlert kind) { frame.events.set(static_cast<std::size_t>(kind)); }
};

TEST_CASE("Gamepad alerts: existing profiles opt in, custom choices and strengths survive named presets") {
    Alerts a;
    a.signal(PadAlert::Interrupt);
    a.tick(0);
    CHECK(a.pulses.empty());
    CHECK(a.pad.rumble(0.5f, 1, 50)); // script rumble still works
    CHECK(a.pad.set_setting("rumble_preset", 1));
    CHECK(a.pad.setting("rumble_health") == 1);
    CHECK(a.pad.setting("rumble_crowd_control") == 1);
    CHECK(a.pad.setting("rumble_interrupt") == 0);
    CHECK(a.pad.set_setting("rumble_preset", 2));
    CHECK(a.pad.setting("rumble_interrupt") == 1);
    CHECK(a.pad.setting("rumble_tell") == 0);
    CHECK(a.pad.set_setting("gamepad.rumble_tell", 1));
    CHECK(a.pad.setting("rumble_preset") == 4);
    CHECK(a.pad.set_setting("rumble_interrupt", 0));
    CHECK(a.pad.set_setting("rumble_tell_intensity", 50));
    CHECK(a.pad.set_setting("rumble_intensity", 40));
    CHECK(a.pad.set_setting("rumble_hp", -1));
    CHECK(a.pad.set_setting("rumble_mana", 95));
    CHECK_FALSE(a.pad.set_setting("rumble_tell", std::numeric_limits<float>::infinity()));
    CHECK_FALSE(a.pad.set_setting("rumble_preset", 5));
    CHECK(a.pad.set_setting("rumble_preset", 3));
    CHECK(a.pad.setting("rumble_interrupt") == 1);
    a.pad.reload();
    CHECK(a.pad.setting("rumble_preset") == 3);
    CHECK(a.pad.set_setting("rumble_preset", 4));
    CHECK(a.pad.setting("rumble_interrupt") == 0);
    CHECK(a.pad.setting("rumble_tell") == 1);
    CHECK(a.pad.setting("rumble_crowd_control") == 1);
    CHECK(a.pad.setting("rumble_hp") == 5);
    CHECK(a.pad.setting("rumble_mana") == 90);
    a.signal(PadAlert::Tell);
    a.tick(10);
    REQUIRE_FALSE(a.pulses.empty());
    CHECK(a.pulses.back().low == doctest::Approx(0.18 * 0.5 * 0.4));
    CHECK(a.pad.set_setting("deadzone", 0.4f));
    CHECK(a.pad.set_setting("rumble_reset", 1));
    CHECK(a.pad.setting("rumble_preset") == 0);
    CHECK(a.pad.setting("rumble_hp") == 25);
    CHECK(a.pad.setting("rumble_intensity") == 100);
    CHECK(a.pad.setting("deadzone") == doctest::Approx(0.4));
}

TEST_CASE("Gamepad alerts: critical health crosses once, rearms after recovery and outranks other cues") {
    Alerts a;
    REQUIRE(a.pad.set_setting("rumble_preset", 3));
    a.frame.health = 23;
    a.tick(0);
    CHECK(a.pulses.empty());
    a.frame.health = 30;
    a.tick(100);
    a.signal(PadAlert::Level);
    a.tick(150);
    a.signal(PadAlert::Interrupt);
    a.frame.health = 25;
    a.tick(170);
    REQUIRE(a.pulses.size() == 2);
    CHECK(a.pulses.back().low == doctest::Approx(.85));
    a.signal(PadAlert::Tell);
    a.tick(350); // gap
    CHECK(a.pulses.size() == 2);
    a.tick(405);
    REQUIRE(a.pulses.size() == 3);
    CHECK(a.pulses.back().ms == 135);
    a.frame.health = 29;
    a.tick(4000);
    a.frame.health = 24;
    a.tick(4200);
    CHECK(a.pulses.size() == 3);
    a.frame.health = 30;
    a.tick(4500);
    a.frame.health = 24;
    a.tick(4600);
    a.tick(5100); // stalled frame skips a late pulse
    CHECK(a.pulses.size() == 4);
    a.frame.dead = true;
    a.tick(5300);
    a.frame.dead = false;
    a.tick(9000);
    CHECK(a.pulses.size() == 4);
}

TEST_CASE("Gamepad alerts: death cancels health pulses without losing a resurrection offer") {
    Alerts a;
    REQUIRE(a.pad.set_setting("rumble_preset", 2));
    a.tick(0);
    a.frame.health = 12;
    a.tick(100);
    a.frame.dead = true;
    a.signal(PadAlert::Resurrection);
    a.tick(200);
    a.tick(335);
    REQUIRE(a.pulses.size() == 2);
    CHECK(a.pulses.back().ms == 100);
    a.tick(400);
    a.tick(600);
    CHECK(a.pulses.size() == 4);
}

TEST_CASE("Gamepad alerts: slider drags update the config and use the client's deferred save") {
    Alerts a;
    int changes = 0;
    a.config.set("gamepad.bind.a", "menu");
    a.pad.set_save_soon([&] { ++changes; });
    REQUIRE(a.pad.set_setting("rumble_preset", 2));
    REQUIRE(a.pad.set_setting("rumble_health_intensity", 45));
    REQUIRE(a.pad.set_setting("gamepad.rumble_health_intensity", 35));
    CHECK(changes == 3);
    CHECK(a.config.get("gamepad.bind.a") == "menu");
    a.pad.reload();
    CHECK(a.pad.setting("rumble_preset") == 4);
    CHECK(a.pad.setting("rumble_health_intensity") == 35);
    CHECK(a.pad.setting("rumble_interrupt") == 1);
}

TEST_CASE("Gamepad alerts: first attack, crowd control and tells do not repeat every frame") {
    Alerts a;
    REQUIRE(a.pad.set_setting("rumble_preset", 3));
    a.tick(0);
    for (std::uint64_t now = 100; now <= 10100; now += 1000) {
        a.signal(PadAlert::Attacked);
        a.tick(now);
    }
    REQUIRE(a.pulses.size() == 1);
    a.signal(PadAlert::Attacked);
    a.tick(18100);
    CHECK(a.pulses.size() == 2);
    a.frame.crowd_control = true;
    a.tick(18120);
    a.tick(22000);
    CHECK(a.pulses.size() == 3);
    a.signal(PadAlert::Tell);
    a.tick(22010);
    a.signal(PadAlert::Tell);
    a.tick(22500);
    CHECK(a.pulses.size() == 4);
}

TEST_CASE("Gamepad alerts: missing resources and rearranged groups do not fabricate warnings") {
    Alerts a;
    REQUIRE(a.pad.set_setting("rumble_preset", 3));
    a.frame.mana = -1;
    a.frame.group[0] = {12, 20};
    a.frame.group[1] = {34, 90};
    a.tick(0);
    a.frame.mana = 10;
    std::swap(a.frame.group[0], a.frame.group[1]);
    a.tick(50);
    CHECK(a.pulses.empty());
    a.frame.group[0].health = 25;
    a.frame.mana = 80;
    a.tick(100);
    REQUIRE(a.pulses.size() == 1);
    CHECK(a.pulses.back().ms == 105);
    a.frame.mana = 20;
    a.tick(1000);
    REQUIRE(a.pulses.size() == 2);
    CHECK(a.pulses.back().ms == 80);
}

TEST_CASE("Gamepad alerts: stop active output and discard remaining pulses on lifecycle changes") {
    Alerts a;
    REQUIRE(a.pad.set_setting("rumble_preset", 2));
    a.signal(PadAlert::Resurrection);
    a.tick(10);
    REQUIRE(a.pulses.size() == 1);
    SUBCASE("unfocused box") {
        a.signal(PadAlert::Tell);
        a.tick(20, false);
    }
    SUBCASE("camp or zone") {
        a.frame.ready = false;
        a.tick(20);
        a.frame.ready = true;
    }
    SUBCASE("disable rumble") { REQUIRE(a.pad.set_setting("rumble", 0)); }
    SUBCASE("disable controller") { REQUIRE(a.pad.set_setting("enabled", 0)); }
    SUBCASE("character change") { a.pad.reload(); }
    SUBCASE("mute intensity") { REQUIRE(a.pad.set_setting("rumble_intensity", 0)); }
    SUBCASE("zero duration") { REQUIRE(a.pad.rumble(1, 1, 0)); }
    REQUIRE(a.pulses.size() == 2);
    CHECK(a.pulses.back().low == 0);
    CHECK(a.pulses.back().high == 0);
    CHECK(a.pulses.back().ms == 0);
    a.tick(210);
    a.tick(410);
    CHECK(a.pulses.size() == 2);
}

TEST_CASE("Gamepad alerts: no retry on failed output and no trailing pulse on a replacement pad") {
    Alerts a;
    REQUIRE(a.pad.set_setting("rumble_preset", 2));
    a.signal(PadAlert::GroupInvite);
    SUBCASE("driver rejected") { a.accept = false; }
    SUBCASE("device switched") { a.accept = true; }
    a.tick(0);
    if (a.accept) ++a.device.generation;
    a.tick(195);
    CHECK(a.pulses.size() == 1);
}

} // namespace
