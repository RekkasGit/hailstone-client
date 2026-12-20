#pragma once

// Which windows a headless box draws on the display (docs/research/headless-boxes.md "Which windows are the box's"):
// those where the player acts on the character's things run in the box's Lua UI and are drawn on the display from
// the box's draw data; views of the world (map, minimap, compass, name plates) and the HUD stay the display's own.
// Both ends read this list: the box draws only these (ui::lua::LuaUi::set_window_filter), the display hides its own
// of the same names while it shows a box.
//
// The pack's windows go by their ui.window names, the modern pack's (ui/modern). Every add-on folder's window (a
// plugin's, an MQ script's: a tag that is not the pack's "") is the box's: it reads the box's own state.

#include <array>
#include <string_view>

namespace hailstone::app {

// (Not chat, the hot bars, buffs or the cast bar: they change every frame or line, which a frame delta sends badly;
// the display draws them from its copy and the box's chat lines, docs/research/headless-boxes.md.)
inline constexpr std::array<std::string_view, 15> kBoxPackWindows = {
    "Inventory",   "Bags",          "Bank",    "Big Bank",              "Guild Bank", "Merchant",       "Loot", "Trade",
    "Give",        "Tradeskills",   "My Spell Book", "Actions", "Alternate Advancement", "Tasks", "Hotbar Manager",
};

// Windows the box's windows open, which the box draws for them (a right click's item display, a spell's, a stack's
// quantity): unlike the list above the display keeps drawing its own of these names too (a chat link's item display is
// the display's). A name is one of these, or one of them with a number after a space ("Item Display 2").
inline constexpr std::array<std::string_view, 3> kBoxAlsoWindows = {"Item Display", "Spell Display", "Quantity"};
inline bool box_also_window(std::string_view name) {
    for (std::string_view w : kBoxAlsoWindows)
        if (name == w || (name.starts_with(w) && name.size() > w.size() + 1 && name[w.size()] == ' ')) return true;
    return false;
}

// Whether the Lua window `name` of folder `tag` ("" the pack's own) is drawn by the box.
inline bool box_window(std::string_view name, std::string_view tag) {
    if (!tag.empty()) return true;
    for (std::string_view w : kBoxPackWindows)
        if (w == name) return true;
    return false;
}

} // namespace hailstone::app
