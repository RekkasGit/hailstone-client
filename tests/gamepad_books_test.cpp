// The gamepad pack's books and lists (ui/gamepad/spells.lua's Find page and moves, abilitybook.lua, aa.lua,
// skills.lua, title.lua), driven with a stand-in pad in menu mode over the shared Session: the game's answers are
// stand-ins (hs.SpellBook, hs.AbilityBook, the AA window's lists, ...) and the test reads what the pack drew and
// what it asked the game to do.
#include <doctest/doctest.h>

#include <cstring>

#include "ui_pack_session.h"

namespace {

// The pad as hs.gamepad gives it: menu mode, `padPress` the button down this frame. Text the pack draws is kept in
// `drawn`; focusId puts the pad's focus on the button of that id as it is drawn (the focusNth-th of that id this
// frame), and forced[id] makes that button report a click once.
constexpr const char* kPadStub = R"lua(
padPress, drawn, focusId, focusNth, forced = nil, {}, nil, nil, {}
hs.gamepad = {
  connected = function() return true end,
  type = function() return 'xbox' end,
  mode = function() return 'menu' end,
  set_mode = function() return 'menu' end,
  pressed = function(b) return b == padPress end,
  down = function(b) return b == padPress end,
  released = function() return false end,
  axis = function() return 0 end,
  glyph = function(b) return string.upper(b) end,
  takes_b = function() end,
  request_focus = function(window) ui.SetWindowFocus(window) end,
}
local drawText = ui.DrawText
ui.DrawText = function(...)
  local n = select('#', ...)
  drawn[#drawn + 1] = tostring(select(n, ...))
  return drawText(...)
end
local button = ui.InvisibleButton
local seen, seenFrame = 0, -1
ui.InvisibleButton = function(id, ...)
  if focusId and id == focusId then
    local frame = ui.GetFrameCount()
    if frame ~= seenFrame then seen, seenFrame = 0, frame end
    seen = seen + 1
    if seen == (focusNth or 1) then
      ui.SetKeyboardFocusHere()
      focusId, focusNth = nil, nil
    end
  end
  local hit = button(id, ...)
  if forced[id] then
    forced[id] = nil
    return true
  end
  return hit
end
function wasDrawn(text)
  for _, t in ipairs(drawn) do
    if t:find(text, 1, true) then return 'yes' end
  end
  return 'no'
end
)lua";

struct GamepadFixture {
    test::ScratchDir scratch;
    ImGuiContext* ctx = nullptr;
    std::unique_ptr<Session> s;

    explicit GamepadFixture(const char* name) : scratch(name) {
        const auto dir = scratch.path();
        fs::create_directories(dir / "game");
        fs::copy(fs::path(__FILE__).parent_path().parent_path() / "ui" / "gamepad", dir / "gamepad",
                 fs::copy_options::recursive);
        ctx = ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures; // 1.92: the atlas is built by NewFrame
        s = std::make_unique<Session>(dir, "gamepad");
        s->display_size = ImVec2(1920.0f, 1080.0f);
        run(kPadStub);
    }
    ~GamepadFixture() {
        s.reset();
        ImGui::DestroyContext(ctx);
    }
    std::string run(const std::string& code) {
        auto* L = s->lua.state();
        const int rc = luaL_dostring(L, code.c_str());
        INFO((rc == LUA_OK ? "" : lua_tostring(L, -1)));
        REQUIRE(rc == LUA_OK);
        const std::string result = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
        lua_settop(L, 0);
        return result;
    }
    void press(const char* button) {
        run(std::string("padPress = '") + button + "'");
        s->frames(1);
        run("padPress = nil");
        s->frames(2);
    }
    // A, as ImGui's navigation takes it (the focused item's activation)
    void press_a() {
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_GamepadFaceDown, true);
        s->frames(1);
        io.AddKeyEvent(ImGuiKey_GamepadFaceDown, false);
        s->frames(2);
    }
    // The button of that id reports a click once (the pad's settling time is long past by then).
    void click(const char* id) {
        run(std::string("forced['") + id + "'] = true");
        s->frames(3);
    }
    void focus(const char* id, int nth = 1) {
        run(std::string("focusId, focusNth = '") + id + "', " + std::to_string(nth));
        s->frames(3);
    }
    // Types `text` (lower-case letters only) on the pack's on-screen keys, then Done.
    void type(const std::string& text) {
        static const char* rows[] = {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.?"};
        for (char ch : text) {
            for (int r = 0; r < 4; ++r) {
                const char* at = std::strchr(rows[r], ch);
                if (!at) continue;
                const std::string id = "##kb" + std::to_string(r + 1) + "_" + std::to_string(at - rows[r] + 1);
                click(id.c_str());
                break;
            }
        }
        click("##kbok");
    }
    // One frame's text, drawn afresh.
    std::string drawn_now(const char* text) {
        run("drawn = {}");
        s->frames(1);
        return run(std::string("return wasDrawn([[") + text + "]])");
    }
};

// The spell book as the game would answer: four spells in two categories, gem 1 holding Courage, sitting.
constexpr const char* kBookStub = R"lua(
shownSpell, swaps, memorized, swapSlot, sitting = nil, {}, {}, nil, true
local shown, label, text = hs.WindowShown, hs.Label, hs.WindowText
hs.WindowShown = function(win)
  if win == "SpellBookWnd" then
    shown(win)
    return true
  end
  return shown(win)
end
hs.Label = function(k, ...)
  if k == 2 then return "20" end
  return label(k, ...)
end
hs.WindowText = function(win, id)
  if win == "SpellBookWnd" then
    if id == "SBW_LeftPageNum" then return "1" end
    if id == "SBW_RightPageNum" then return "2" end
    if id == "SBW_SpellName0" then return "Courage" end
    if id == "SBW_SpellName1" then return "Minor Healing" end
    return ""
  end
  return text(win, id)
end
local function spell(slot, id, name, level, cat, sub, beneficial, gem)
  return { slot = slot, id = id, name = name, icon = 0, level = level, mana = 10, endurance = 0, castTime = 1500,
    recastTime = 0, range = 100, beneficial = beneficial, skillName = "Alteration", categoryName = cat,
    subcategoryName = sub, gem = gem }
end
hs.SpellBook = function()
  return { spell(0, 200, "Courage", 1, "Statistic Buffs", "Armor Class", true, 0),
    spell(1, 201, "Minor Healing", 1, "Heals", "Heals", true),
    spell(2, 202, "Strike", 4, "Direct Damage", "Magic", false),
    spell(3, 203, "Greater Healing", 34, "Heals", "Heals", true) }
end
hs.SpellBookState = function()
  return { open = true, sitting = sitting, sittingOrMounted = sitting, usableGems = 8, swapSlot = swapSlot,
    gems = { 200, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 } }
end
hs.SpellDetails = function(id) return "Spell", "Desc" .. id .. "<BR>Increase hit points" end
hs.ShowSpell = function(id) shownSpell = id end
hs.SpellBookSwap = function(slot)
  swaps[#swaps + 1] = slot
  if swapSlot == slot then swapSlot = nil elseif swapSlot then swapSlot = nil else swapSlot = slot end
end
hs.SpellBookMemorize = function(slot, gem) memorized[#memorized + 1] = slot .. ":" .. gem end
)lua";

} // namespace

TEST_CASE("UI packs (gamepad): the spell book moves a spell with X, and LT finds, filters, details and memorizes") {
    GamepadFixture f("ui_gamepad_book_find_test");
    f.run(kBookStub);
    f.s->frames(245);
    REQUIRE(f.drawn_now("Spell Book") == "yes");

    // X on a page spell picks it up to move (the stock right click); X on another slot swaps the two
    f.focus("##s");
    CHECK(f.drawn_now("Move") == "yes");
    f.press("x");
    CHECK(f.run("return tostring(swapSlot)") == "0");
    CHECK(f.drawn_now("Put back") == "yes");
    f.focus("##s", 2);
    f.press("x");
    CHECK(f.run("return table.concat(swaps, ',')") == "0,1");
    // X on a gem still forgets
    f.focus("##g");
    CHECK(f.drawn_now("Forget") == "yes");

    // LT: the Find page, every spell with the focused one's details
    f.press("lt");
    CHECK(f.drawn_now("Find Spells") == "yes");
    CHECK(f.drawn_now("Greater Healing") == "yes");
    CHECK(f.drawn_now("4 of 4 spells shown") == "yes");
    CHECK(f.drawn_now("Desc200") == "yes"); // sorted by level: Courage first, focused
    f.press("y");
    CHECK(f.run("return tostring(shownSpell)") == "200");

    // the search, on the keys: "heal" leaves the two heals
    f.click("##fsearch");
    f.type("heal");
    CHECK(f.drawn_now("2 of 4 spells shown") == "yes");
    CHECK(f.drawn_now("Strike") == "no");
    // the level: up to the character's level (20) leaves Minor Healing
    f.click("##flevel");
    CHECK(f.drawn_now("1 of 4 spells shown") == "yes");
    CHECK(f.drawn_now("Greater Healing") == "no");
    // Clear, then the category list: Direct Damage (its count drawn) leaves Strike
    f.click("##fclear");
    CHECK(f.drawn_now("4 of 4 spells shown") == "yes");
    f.click("##fcat");
    CHECK(f.drawn_now("All categories") == "yes");
    CHECK(f.drawn_now("Direct Damage") == "yes");
    f.focus("##row", 2); // All, Direct Damage, its Magic, Heals, ... (sorted): row 2 is Direct Damage
    f.press_a();
    CHECK(f.drawn_now("1 of 4 spells shown") == "yes");
    CHECK(f.drawn_now("Strike") == "yes");

    // A on Strike: the gems to memorize into; gem 1 holds Courage, gem 2 is empty
    f.focus("##row");
    f.press_a();
    CHECK(f.drawn_now("Memorize Strike into") == "yes");
    f.focus("##row");
    f.press_a();
    CHECK(f.run("return #memorized") == "0"); // gem 1 is not empty
    CHECK(f.drawn_now("forget it first") == "yes");
    f.focus("##row", 2);
    f.press_a();
    CHECK(f.run("return table.concat(memorized, ',')") == "2:1");

    // X moves it in the book from here too; B goes back to the pages, then closes the book
    f.focus("##row");
    f.press("x");
    CHECK(f.run("return swaps[#swaps]") == "2");
    f.press("b");
    CHECK(f.drawn_now("Pages 1 - 2") == "yes");
    CHECK(ImGui::FindWindowByName("UI errors") == nullptr);
}
