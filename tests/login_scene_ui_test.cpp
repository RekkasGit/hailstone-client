// The login screen's character scene layout (ui/modern/lib/login_scene.lua) and the Modern login screen over Dear
// ImGui: the scene area passed to the client, the crest and note, and the sign-in card at the left with the scene up
// (centred without it).
#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>

#include <imgui.h>
#include <lua.hpp>

#include "ui_pack_session.h"

namespace {

struct PureLua {
    lua_State* L = luaL_newstate();
    PureLua() {
        luaL_openlibs(L);
        const auto file = fs::path(__FILE__).parent_path().parent_path() / "ui" / "modern" / "lib" / "login_scene.lua";
        if (luaL_dofile(L, file.string().c_str()) != LUA_OK) {
            error = lua_tostring(L, -1) ? lua_tostring(L, -1) : "load error";
            lua_settop(L, 0);
            return;
        }
        lua_setglobal(L, "LS");
    }
    ~PureLua() { lua_close(L); }
    std::string operator()(const std::string& code) {
        if (luaL_dostring(L, code.c_str()) != LUA_OK) {
            std::string e = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error";
            lua_settop(L, 0);
            return "error: " + e;
        }
        std::string out = lua_isnil(L, -1) ? "nil" : luaL_tolstring(L, -1, nullptr);
        lua_settop(L, 0);
        return out;
    }
    std::string error;
};

} // namespace

TEST_CASE("login scene layout: Area, Crest and Note") {
    PureLua lua;
    REQUIRE(lua.error.empty());
    // Area: the place beside the sign-in card (1600x900, s=1, card 440, top 82).
    CHECK(lua("local r = LS.Area({width=1600,height=900},1,440,82) "
              "return string.format('%.1f %.1f %.1f %.1f', r.x0, r.y0, r.x1, r.y1)") ==
          "474.0 82.0 1584.0 884.0");
    CHECK(lua("return tostring(LS.Area({width=670,height=900},1,440,82) ~= nil)") == "true");
    CHECK(lua("return tostring(LS.Area({width=669,height=900},1,440,82) == nil)") == "true");
    CHECK(lua("return tostring(LS.Area({width=1600,height=318},1,440,82) ~= nil)") == "true");
    CHECK(lua("return tostring(LS.Area({width=1600,height=317},1,440,82) == nil)") == "true");

    // Crest: 13% of the smaller of width and 16:9 height, right and bottom margins from the window's width.
    CHECK(lua("local r = LS.Crest({width=1600,height=900},1,{}) "
              "return string.format('%.1f %.1f %.1f %.1f', r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0)") ==
          "1366.4 672.8 208.0 208.0");
    CHECK(lua("local r = LS.Crest({width=1024,height=768},1,{}) "
              "return string.format('%.1f', r.x1 - r.x0)") == "133.1");
    CHECK(lua("return tostring(LS.Crest({width=430,height=430},1,{}) == nil)") == "true");
    CHECK(lua("return tostring(LS.Crest({width=431,height=430},1,{}) ~= nil)") == "true");
    // A panel in its corner (or within 8*s of it) hides the crest; a far card does not.
    CHECK(lua("return tostring(LS.Crest({width=1600,height=900},1,"
              "{{x0=1300,y0=700,x1=1500,y1=800}}) == nil)") == "true");
    CHECK(lua("return tostring(LS.Crest({width=1600,height=900},1,"
              "{{x0=1360,y0=700,x1=1364,y1=800}}) == nil)") == "true");
    CHECK(lua("return tostring(LS.Crest({width=1600,height=900},1,"
              "{{x0=100,y0=100,x1=200,y1=200}}) ~= nil)") == "true");

    // Note: bottom right with the 16*s margin; above or below a card it touches; nil when neither fits.
    CHECK(lua("local r = LS.Note({width=1600,height=900},1,200,20,{}) "
              "return string.format('%.1f %.1f %.1f %.1f', r.x0, r.y0, r.x1, r.y1)") ==
          "1384.0 864.0 1584.0 884.0");
    CHECK(lua("local r = LS.Note({width=1600,height=900},1,200,20,"
              "{{x0=1300,y0=850,x1=1500,y1=890}}) "
              "return string.format('%.1f %.1f %.1f %.1f', r.x0, r.y0, r.x1, r.y1)") ==
          "1384.0 822.0 1584.0 842.0");
    CHECK(lua("local r = LS.Note({width=1600,height=900},1,200,20,"
              "{{x0=1300,y0=10,x1=1500,y1=870}}) "
              "return string.format('%.1f %.1f', r.y0, r.y1)") == "878.0 898.0");
    CHECK(lua("return tostring(LS.Note({width=1600,height=900},1,200,20,"
              "{{x0=0,y0=0,x1=1600,y1=900}}) == nil)") == "true");
}

TEST_CASE("Modern login screen: the scene card at the left, centred without the scene, the note, no Lua error") {
    fs::path src = fs::path(__FILE__).parent_path().parent_path() / "ui" / "modern";
    hailstone::test::ScratchDir dir_scratch("login_scene_ui_test");
    fs::path dir = dir_scratch.path();
    fs::create_directories(dir / "game");
    fs::copy(src, dir / "modern", fs::copy_options::recursive);
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    {
        Session s(dir, "modern");
        s.host.in_game = s.host.ui_ready = false;
        REQUIRE(luaL_dostring(s.lua.state(),
                              "hs.InGame = function() return false end; hs.UI.session.InGame = hs.InGame") == LUA_OK);
        ui::LoginView login;
        login.servers_dir = dir / "servers";
        login.ui_packs = {{"modern", "Modern", "", "mouse", false, {}}};
        login.ui = login.default_ui = "modern";
        ServerProfile p;
        p.id = "alpha";
        p.name = "Alpha";
        p.host = "127.0.0.1";
        p.username = "first";
        p.accounts = {{"first", "Bob", "World One", {{"Bob", "World One", 12, "WAR/PAL/MNK"}}, false, false}};
        login.profiles = {p};
        ui::select_profile(login, 0);
        login.show_character = true;
        login.scene = true;
        s.host.login = &login;
        REQUIRE(luaL_dostring(s.lua.state(), R"lua(
NOTE_DRAWN = false
CLASS_COLOR, CLASS_LINES = {}, {}
SEEN_LABELS, SEEN_CHECK, CHECK_VALUE, CLICK_CHECK = {}, false, nil, false
local drawText, textColored, checkbox = ui.DrawText, ui.TextColored, ui.Checkbox
ui.DrawText = function(x, y, r, g, b, a, text, ...)
  if text == "Log in once to see this character here" then NOTE_DRAWN = true end
  if text == "WAR" or text == "PAL" or text == "MNK" then CLASS_COLOR[text] = { r, g, b } end
  if type(text) == "string" and text:find("WAR/PAL/MNK", 1, true) then CLASS_LINES[#CLASS_LINES + 1] = text end
  return drawText(x, y, r, g, b, a, text, ...)
end
ui.TextColored = function(r, g, b, a, text, ...)
  if type(text) == "string" then SEEN_LABELS[text] = true end
  return textColored(r, g, b, a, text, ...)
end
ui.Checkbox = function(id, value, ...)
  if id == "##login_character" then
    SEEN_CHECK = true
    CHECK_VALUE = value
    if CLICK_CHECK then CLICK_CHECK = false; return not value, true end
  end
  return checkbox(id, value, ...)
end
)lua") == LUA_OK);
        auto no_errors = [] { return ImGui::FindWindowByName("UI errors") == nullptr; };
        auto card_x = [] {
            ImGuiWindow* w = ImGui::FindWindowByName("###modern.pregame.login");
            return w ? w->Pos.x : -1.0f;
        };
        auto note_drawn = [&] { return s.lua.run_for_test("", "return NOTE_DRAWN") == "true"; };
        auto class_colored = [&](const char* name, int r, int g, int b) {
            const std::string code = std::string("local c = CLASS_COLOR['") + name + "'] return c ~= nil and " +
                                     "math.abs(c[1] - " + std::to_string(r) + "/255) < 0.01 and math.abs(c[2] - " +
                                     std::to_string(g) + "/255) < 0.01 and math.abs(c[3] - " + std::to_string(b) +
                                     "/255) < 0.01";
            return s.lua.run_for_test("", code) == "true";
        };
        bool has_login_character = false;
        int login_character_option = 0;
        s.host.find_option = [&](std::string_view name) -> std::optional<int> {
            if (has_login_character && name == "login_character") return login_character_option;
            return std::nullopt;
        };
        s.host.set_option = [&](std::string_view name, int value) {
            if (name == "login_character") login_character_option = value;
        };

        // With the scene the sign-in card stands at the left (x = margin 16); the scene area is passed to the client.
        // The classes of the row take their class colours (WAR, PAL and MNK of the stock palette).
        s.frames(3);
        CHECK(no_errors());
        CHECK(card_x() == doctest::Approx(16.0f).epsilon(0.01));
        CHECK(ImGui::FindWindowByName("###modern.pregame.login.scene") != nullptr);
        REQUIRE(login.scene_area);
        CHECK((*login.scene_area)[0] == doctest::Approx(474.0f / 1600.0f));
        CHECK((*login.scene_area)[2] == doctest::Approx(1584.0f / 1600.0f));
        CHECK((*login.scene_area)[3] == doctest::Approx(884.0f / 900.0f));
        CHECK_FALSE(note_drawn());
        CHECK(class_colored("WAR", 0xdb, 0xa7, 0x74));
        CHECK(class_colored("PAL", 0xbf, 0xa6, 0xfa));
        CHECK(class_colored("MNK", 0xe3, 0xd6, 0x77));
        CHECK(s.lua.run_for_test("", "return #CLASS_LINES == 0") == "true");

        // Without the option the row is one muted line with the classes together (no class colours).
        login.show_character = false;
        REQUIRE(luaL_dostring(s.lua.state(), "CLASS_COLOR, CLASS_LINES = {}, {}") == LUA_OK);
        s.frames(2);
        CHECK(s.lua.run_for_test("", "return CLASS_COLOR.WAR == nil") == "true");
        CHECK(s.lua.run_for_test("", "return CLASS_LINES[1] ~= nil and "
                                     "CLASS_LINES[1]:find('Level 12 WAR/PAL/MNK', 1, true) ~= nil") == "true");
        login.show_character = true;

        // Without the scene the card is centred as before, and the option still sends the scene area so it can load.
        login.scene = false;
        s.frames(3);
        CHECK(no_errors());
        CHECK(card_x() == doctest::Approx((1600.0f - 440.0f) / 2.0f).epsilon(0.01));
        REQUIRE(login.scene_area);
        CHECK((*login.scene_area)[0] == doctest::Approx(474.0f / 1600.0f));

        // The note for a picked character without a saved look; the card stays centred without the scene.
        login.scene_note = true;
        s.frames(3);
        CHECK(no_errors());
        CHECK(card_x() == doctest::Approx((1600.0f - 440.0f) / 2.0f).epsilon(0.01));
        CHECK(note_drawn());
        login.scene_note = false;
        REQUIRE(luaL_dostring(s.lua.state(), "NOTE_DRAWN = false") == LUA_OK);
        s.frames(2);
        CHECK_FALSE(note_drawn());

        // A panel beside the scene card, and in the card's place on a screen too narrow for both.
        login.scene = true;
        REQUIRE(luaL_dostring(s.lua.state(), "ui.SetSetting('test.login', 'settings')") == LUA_OK);
        s.host.login = nullptr;
        s.frames(2);
        s.host.login = &login;
        s.frames(3);
        CHECK(no_errors());
        CHECK(card_x() == doctest::Approx(16.0f).epsilon(0.01));
        ImGuiWindow* panel = ImGui::FindWindowByName("###modern.pregame.login.settings");
        REQUIRE(panel);
        CHECK(panel->Pos.x == doctest::Approx(16.0f + 440.0f + 18.0f).epsilon(0.01));

        // The settings card's "Show character" row only with the option; a click sets it to 1.
        REQUIRE(luaL_dostring(s.lua.state(),
                              "SEEN_LABELS, SEEN_CHECK, CHECK_VALUE, CLICK_CHECK = {}, false, nil, false") == LUA_OK);
        has_login_character = false;
        s.frames(2);
        CHECK(no_errors());
        CHECK(s.lua.run_for_test("", "return SEEN_LABELS['Show character'] == nil and not SEEN_CHECK") == "true");
        has_login_character = true;
        login_character_option = 0;
        REQUIRE(luaL_dostring(s.lua.state(),
                              "SEEN_LABELS, SEEN_CHECK, CHECK_VALUE, CLICK_CHECK = {}, false, nil, false") == LUA_OK);
        s.frames(2);
        CHECK(no_errors());
        CHECK(s.lua.run_for_test("", "return SEEN_LABELS['Show character'] == true and "
                                     "SEEN_LABELS['Shows your picked character here. Takes extra loading time and power'] "
                                     "== true and SEEN_CHECK == true and CHECK_VALUE == false") == "true");
        REQUIRE(luaL_dostring(s.lua.state(), "CLICK_CHECK = true") == LUA_OK);
        s.frames(2);
        CHECK(login_character_option == 1);

        s.display_size = ImVec2(700, 900);
        s.frames(3);
        CHECK(no_errors());
        panel = ImGui::FindWindowByName("###modern.pregame.login.settings");
        REQUIRE(panel);
        CHECK(panel->Pos.x == doctest::Approx(16.0f).epsilon(0.01));
    }
    ImGui::DestroyContext(ctx);
}
