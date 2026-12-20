#pragma once

// Which windows a headless box draws on the display (docs/research/headless-boxes.md "Which windows are the box's"):
// every window is the box's, run in the box's Lua UI against its own state and drawn on the display from the box's
// draw data, unless it is one of the display's: its views of the world and the HUD, which read the copy and change
// every frame (the map, the gauges, buffs, the cast bar, the hot bars, chat), and its own settings and screens.
// Both ends read these lists: the box draws only its windows (ui::lua::LuaUi::set_window_filter), the display hides
// its own of the same names while it shows a box.
//
// The pack's windows go by their ui.window names, the modern pack's (ui/modern); a name listed also stands for the
// numbered copies of it ("Chat 2", "Hotbuttons 3", "Item Display 2"). Every add-on folder's window (a plugin's, an MQ
// script's: a tag that is not the pack's "") is the box's: it reads the box's own state.
//
// The lists are the modern pack's: with another pack (the Gamepad pack's windows go by other names) a shown box's
// windows are not drawn remotely, and the display draws all of its own (kBoxWindowsPack).

#include <array>
#include <string_view>

namespace hailstone::app {

inline constexpr std::string_view kBoxWindowsPack = "modern";

namespace detail {
// `name` is `base`, or `base`, a space and a number: its numbered copies ("Chat 2"), not another window whose name
// starts with it ("Group Invite").
inline bool window_named(std::string_view name, std::string_view base) {
    if (name == base) return true;
    if (name.size() < base.size() + 2 || !name.starts_with(base) || name[base.size()] != ' ') return false;
    for (const char c : name.substr(base.size() + 1))
        if (c < '0' || c > '9') return false;
    return true;
}
} // namespace detail

// The display's own windows, never the box's. The views of the world and the HUD: they read what the copy already
// has and change every frame or line, which a frame delta sends badly (the hot bars' and buffs' timers, chat's lines,
// fed by the box's own lines), and their few actions go to the box as commands (a hot button's press, a map click's
// target). Then the display's own settings, layouts and screens.
inline constexpr std::array<std::string_view, 59> kDisplayPackWindows = {
    // the world and the HUD
    "Map", "Minimap", "Map Toolbar", "Edit Map Label", "Compass", "Zone Path", "Zone Guide", "Tracking",
    "Aggro Meter", "Extended Target", "Target", "Target of Target", "Player", "Group", "Pet", "Raid", "Breath",
    "Cast", "Spell Gems", "Buffs", "Songs", "Potion Belt", "Auras", "Network Bar", "Cursor Item", "Hotbuttons",
    "Chat", "Alarm", "Alert History", "Quest Tracker", "Spirit Shroud Progress", "EQ Button", "EQ Menu", "Game Menus",
    // the display's own
    "Options", "Video Modes", "Individual Sounds", "Load Skin", "Layout Profiles", "Copy Layout",
    "Unit Frame Manager", "Buff & Song Bar Manager", "Chat Window Manager", "Nameplate Manager", "Box Set", "Login",
    "Server Select", "Character Select", "Character Creation", "Crash Report", "Bug Report", "Send Feedback",
    "Web Browser", "Help", "Tip of the Day", "Server add-ons", "Server Plugins", "Server Management",
    "Item Preview", // (a 3D view: the display's renderer)
};

// Windows both draw: the box's windows open them in the box (a right click's item display, a stack's quantity, a
// confirmation), and the display's own windows open them on the display (a chat link's item display, its own
// questions), so the display does not hide its own of these names.
inline constexpr std::array<std::string_view, 9> kBoxAlsoWindows = {
    "Item Display", "Spell Display", "Quantity", "Confirmation Dialog Box", "Large Dialog", "Enter Text",
    "Color Picker", "Icon Selection", "UI errors",
};

inline bool display_window(std::string_view name) {
    for (std::string_view w : kDisplayPackWindows)
        if (detail::window_named(name, w)) return true;
    return false;
}
inline bool box_also_window(std::string_view name) {
    for (std::string_view w : kBoxAlsoWindows)
        if (detail::window_named(name, w)) return true;
    return false;
}

// Whether the Lua window `name` of folder `tag` ("" the pack's own) is the box's alone: drawn by the box, and the
// display's own of that name hidden while it shows the box.
inline bool box_window(std::string_view name, std::string_view tag) {
    if (!tag.empty()) return true;
    return !display_window(name) && !box_also_window(name);
}

} // namespace hailstone::app
