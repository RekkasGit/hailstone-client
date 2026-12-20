#pragma once

// What a window showing a headless box (step 3d, docs/research/headless-boxes.md "Attaching") lets its keys do while
// the box is view only (until step 4 sends input to the box): the key commands that touch only this window (its
// windows shown or hidden, the chat input, the camera, the hot bars' pages, a screenshot) act; any other (moving,
// targeting, attacking, a hot button, sitting) would act on the copy alone and is refused.

#include "app/lua_ui_menu.h"
#include "game/chat_input.h"
#include "game/keymap.h"

namespace hailstone::app {

inline bool box_view_command(int command) {
    using C = game::KeyCommand;
    const auto is = [&](C c) { return command == static_cast<int>(c); };
    if (command >= game::kChatKeyFirst && command <= game::kChatKeyLast) return true; // (what is sent is refused)
    if (command == kAbilityBookCommand || command == kInventoryManagerCommand) return true;
    if (command >= static_cast<int>(C::HOTPAGE1_1) && command <= static_cast<int>(C::HOTPAGE10_10)) return true;
    // The spell book is left out: opening it sits the player down (a stand state the box's would not put back).
    if (is(C::SPELLBOOK)) return false;
    if (toggle_command_window(command)) return true;
    for (const C c : {C::FULLSCREEN, C::CLOSE_TOP_WINDOW, C::MOUSELOOK, C::MOUSELOOK_ENGAGE, C::TOGGLECAM,
                      C::FIRST_PERSON_CAMERA, C::OVERHEAD_CAMERA, C::CHASE_CAMERA, C::USER1_CAMERA, C::USER2_CAMERA,
                      C::TETHER_CAMERA, C::TOGGLE_GUILDMGMTWIN, C::TOGGLE_RAIDWIN, C::TOGGLE_FRIENDSWIN, C::INVENTORY,
                      C::OPEN_INV_BAGS, C::CLOSE_INV_BAGS, C::TOGGLE_INV_BAGS, C::MAIN, C::ABILITIES, C::COMBAT,
                      C::SOCIALS, C::TOGGLE_MAINMENUWIN, C::TOGGLE_SKILLS_WND, C::CMD_TOGGLE_COMBAT_ABILITY_WIN,
                      C::TOGGLE_HOTBOX1WIN, C::TOGGLE_OPTIONSWIN, C::SCREENCAP, C::TELL, C::REPLY, C::CMDMODE_SAY,
                      C::CMDMODE_EMOTE, C::HISTORY_UP, C::HISTORY_DOWN, C::PAGEUP, C::PAGEDOWN, C::CYCLEREPLY,
                      C::CYCLEREPLY_BACK, C::CLIP_IN, C::CLIP_OUT, C::TOGGLE_CONTEXTMENUS, C::CMD_TOGGLE_BANK_BAGS})
        if (is(c)) return true;
    return false;
}

} // namespace hailstone::app
