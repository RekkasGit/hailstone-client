// The Options window's QoL tab switches (game/qol_options.h): defaults, option names and settings keys.

#include <doctest/doctest.h>

#include <fstream>
#include <iterator>
#include <string>

#include "core/config.h"
#include "game/qol_options.h"

using namespace hailstone;
using namespace hailstone::game;

TEST_CASE("qol options: every switch is on by default") {
    Config c;
    QolOptions o = load_qol_options(c);
    CHECK(o.npc_level);
    CHECK(o.npc_class);
    CHECK(o.map_click_target);
    CHECK(o.map_shift_nav);
    for (auto name : {"qol_npc_level", "qol_npc_class", "qol_map_click_target", "qol_map_shift_nav"})
        CHECK(qol_option(o, name) == 1);
}

TEST_CASE("qol options: set by option name, stored under qol.* and loaded again") {
    QolOptions o;
    CHECK(set_qol_option(o, "qol_npc_class", 0));
    CHECK(set_qol_option(o, "qol_map_shift_nav", 0));
    CHECK_FALSE(o.npc_class);
    CHECK_FALSE(o.map_shift_nav);
    CHECK(set_qol_option(o, "qol_map_shift_nav", 5)); // any non-zero value is on
    CHECK(o.map_shift_nav);
    CHECK(set_qol_option(o, "qol_map_shift_nav", 0));

    Config c;
    store_qol_options(o, c);
    CHECK(c.get_string("qol.npc_class", "") == "0");
    CHECK(c.get_string("qol.npc_level", "") == "1");
    QolOptions back = load_qol_options(c);
    CHECK(back.npc_level);
    CHECK_FALSE(back.npc_class);
    CHECK(back.map_click_target);
    CHECK_FALSE(back.map_shift_nav);
    CHECK(qol_option(back, "qol_npc_class") == 0);
}

TEST_CASE("qol options: other names are not theirs") {
    QolOptions o;
    CHECK_FALSE(qol_option(o, "npc_level"));
    CHECK_FALSE(qol_option(o, "qol_map_npcs")); // the /mapfilter rows are answered by the client, not here
    CHECK_FALSE(set_qol_option(o, "plate_font_size", 20));
    CHECK(o.npc_level);
}

TEST_CASE("qol options: both UI packs' Options windows have the QoL tab, which holds Spell Slot Details") {
    for (const char* pack : {"modern", "gamepad"}) {
        std::ifstream in(std::string(HAILSTONE_SOURCE_DIR "/ui/") + pack + "/options.lua", std::ios::binary);
        REQUIRE(in);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        INFO(pack);
        CHECK(text.find("\"QoL\"") != std::string::npos);
        for (const char* name : {"\"qol_map_npcs\"", "\"qol_map_target_line\"", "\"qol_map_held\""}) {
            CAPTURE(name);
            CHECK(text.find(name) != std::string::npos);
        }
        // moved, not copied: one row, at the top of the QoL tab's own function (modern) or page (gamepad)
        const auto tab = text.find(std::string(pack) == "modern" ? "local function qolTab()" : "{ \"QoL\", function()");
        const auto first = text.find("\"show_extended_spell_data\"");
        REQUIRE(tab != std::string::npos);
        REQUIRE(first != std::string::npos);
        CHECK(first > tab);
        CHECK(first < tab + 1000);
        CHECK(text.find("\"show_extended_spell_data\"", first + 1) == std::string::npos);
    }
}
