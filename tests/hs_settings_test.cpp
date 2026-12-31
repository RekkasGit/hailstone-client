// /hssetting (app/hs_settings.h): the settings it knows, their values in words and numbers, and what it says.
#include <doctest/doctest.h>

#include <map>
#include <string>
#include <vector>

#include "app/hs_settings.h"

using namespace hailstone::app;
using Lines = std::vector<std::string>;

namespace {

// The client's options as ClientApp has them.
struct FakeClient {
    std::map<std::string, int, std::less<>> options{{"light_tweaks", 0}, {"lighting", 2}, {"shadows", 2},
                                                    {"view_distance", 6}, {"grass_tweaks", 0}, {"render_scale", 100},
                                                    {"max_camera_distance", 150}, {"upscaler", 1}, {"streamer_mode", 0}};
    int sets = 0;
    HsSettingHost host() {
        return {[this](std::string_view o) -> std::optional<int> {
                    const auto it = options.find(o);
                    return it == options.end() ? std::nullopt : std::optional<int>(it->second);
                },
                [this](std::string_view o, int value) {
                    ++sets;
                    options.find(o)->second = value;
                },
                [](std::string_view o) {
                    return o == "light_tweaks" ? Lines{"Default", "True Dark", "Dark Mode", "Custom"}
                                               : Lines{"Default", "Old", "Custom"};
                }};
    }
    Lines run(std::string_view args) { return run_hssetting(args, host()); }
};

} // namespace

TEST_CASE("/hssetting: a light tweak by name, with or without quotes, in any case") {
    FakeClient c;
    CHECK(c.run("light_tweak \"true dark\"") == Lines{"Light tweak: True Dark."});
    CHECK(c.options["light_tweaks"] == 1);
    CHECK(c.run("lighttweak dark mode") == Lines{"Light tweak: Dark Mode."});
    CHECK(c.options["light_tweaks"] == 2);
    CHECK(c.run("  LIGHT_TWEAKS   DEFAULT  ") == Lines{"Light tweak: Default."});
    CHECK(c.options["light_tweaks"] == 0);
    const int sets = c.sets;
    CHECK(c.run("light_tweak custom") ==
          Lines{"Light tweak does not take \"custom\". It takes: Default, True Dark, Dark Mode."});
    CHECK(c.run("light_tweak dark").front().starts_with("Light tweak does not take \"dark\"."));
    CHECK(c.sets == sets);
    c.options["light_tweaks"] = 3; // sliders matching none
    CHECK(c.run("light_tweak") == Lines{"Light tweak: Custom. It takes: Default, True Dark, Dark Mode."});
    // The other lightings show little of it.
    c.options["lighting"] = 0;
    const auto lines = c.run("light_tweak true dark");
    REQUIRE(lines.size() == 2);
    CHECK(lines[1].find("modern lighting only") != std::string::npos);
}

TEST_CASE("/hssetting: words and numbers as Options shows them") {
    FakeClient c;
    CHECK(c.run("shadows high") == Lines{"Shadows: High."});
    CHECK(c.options["shadows"] == 3);
    CHECK(c.run("shadows 2048").front() == "Shadows does not take \"2048\". It takes: Off, Low, Medium, High.");
    CHECK(c.run("lighting smooth").empty()); // the lighting says so itself
    CHECK(c.options["lighting"] == 1);
    CHECK(c.run("view_distance 3.5") == Lines{"View distance: 3.50x."});
    CHECK(c.options["view_distance"] == 10);
    CHECK(c.run("viewdistance 1x") == Lines{"View distance: 1.00x."});
    CHECK(c.options["view_distance"] == 0);
    CHECK(c.run("view_distance") == Lines{"View distance: 1.00x. It takes: 1.00x to 6.00x."});
    CHECK(c.run("max_camera_distance 200") == Lines{"Max camera zoom: 200 units."});
    CHECK(c.run("max_camera_distance 90 units") == Lines{"Max camera zoom: 90 units."});
    CHECK(c.run("render_scale 75 %") == Lines{"Render scale: 75%."});
    CHECK(c.options["render_scale"] == 75);
    CHECK(c.run("grass_tweaks old") == Lines{"Grass preset: Old."});
    CHECK(c.run("grass_tweak default") == Lines{"Grass preset: Default."});
}

TEST_CASE("/hssetting: hailstone.ini's name for a setting works too") {
    FakeClient c;
    CHECK(c.run("display.shadows off") == Lines{"Shadows: Off."});
    CHECK(c.run("Display.Max_Camera_Distance 60") == Lines{"Max camera zoom: 60 units."});
}

TEST_CASE("/hssetting: a value out of range or not one changes nothing") {
    FakeClient c;
    for (const char* line : {"render_scale 20", "render_scale 101", "render_scale -5", "render_scale nan", "render_scale",
                             "render_scale fast", "render_scale 50 60", "max_camera_distance 9", "view_distance 6.5",
                             "shadows \"\"", "shadows \"high\" now"}) {
        CAPTURE(line);
        CHECK(c.run(line).size() == 1);
        CHECK(c.sets == 0);
    }
    CHECK(c.run("render_scale 20").front() == "Render scale does not take \"20\". It takes: 33% to 100%.");
}

TEST_CASE("/hssetting: render scale says when the upscaler is off, where it does nothing") {
    FakeClient c;
    c.options["upscaler"] = 0;
    const auto lines = c.run("render_scale 50");
    REQUIRE(lines.size() == 2);
    CHECK(lines[1].find("upscaler is off") != std::string::npos);
    CHECK(c.run("render_scale 100").size() == 1);
}

TEST_CASE("/hssetting: alone it lists the settings; one not in the list cannot be set") {
    FakeClient c;
    const auto usage = c.run("");
    REQUIRE(usage.size() == 2);
    CHECK(usage[0].starts_with("Usage: /hssetting <name> [value]"));
    CHECK(usage[1] == "Settings: light_tweak, lighting, shadows, view_distance, grass_tweaks, render_scale, "
                      "max_camera_distance.");
    // An option of the client's, but not one a script's line may change.
    CHECK(c.run("streamer_mode 1") == Lines{"There is no setting named \"streamer_mode\".", usage[1]});
    CHECK(c.sets == 0);
    c.options.erase("render_scale"); // a client without it
    CHECK(c.run("render_scale 50") == Lines{"Render scale cannot be set here."});
}

TEST_CASE("/hssetting: a value's quotes") {
    CHECK(hssetting_value("\"dark mode\"") == "dark mode");
    CHECK(hssetting_value("  \" dark mode \"  ") == "dark mode");
    CHECK(hssetting_value("dark mode") == "dark mode");
    CHECK(hssetting_value("\"dark mode") == "dark mode");
    CHECK(hssetting_value("").empty());
    CHECK(hssetting_value("\"\"").empty());
    CHECK(hssetting_value("\"dark\" mode").empty()); // more after it
}
