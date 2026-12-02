#pragma once

// The Options window's QoL tab (docs/dev-ui.md "QoL tab"): Hailstone's own display conveniences, each a switch, none
// the original's. The ideas come from the hailstone-qol add-on (THIRD_PARTY.md); the code is the client's own.
//
// The switches kept here are the client's (hailstone.ini qol.*), for every character. The tab also shows switches
// kept elsewhere: Show extended spell data (a per-character client option, game/client_options.h) and two pairs of
// /mapfilter filters (mq/map_filter.h, set_map_npcs_con / set_map_target_line).

#include <optional>
#include <string_view>

namespace hailstone { class Config; }

namespace hailstone::game {

struct QolOptions {
    bool npc_level = true;        // an NPC's level on its name plate, in the target window and on map labels
    bool npc_class = true;        // an NPC's class tag (playable classes only) on its name plate and in the target window
    bool map_click_target = true; // a click on an NPC's map mark targets it
    bool map_shift_nav = true;    // Shift + click on the map walks there (the navigator)
};

// hailstone.ini qol.npc_level, qol.npc_class, qol.map_click_target, qol.map_shift_nav.
QolOptions load_qol_options(const Config& config);
void store_qol_options(const QolOptions& options, Config& config);

// The options (hs.Option / hs.SetOption): qol_npc_level, qol_npc_class, qol_map_click_target, qol_map_shift_nav, each
// 0 / 1. nullopt / false for another name.
std::optional<int> qol_option(const QolOptions& options, std::string_view name);
bool set_qol_option(QolOptions& options, std::string_view name, int value);

} // namespace hailstone::game
