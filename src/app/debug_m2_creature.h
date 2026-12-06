#pragma once

// /debug_m2_creature_change: the target (else yourself) drawn as an M2 creature of the archive folder, to try a
// CreatureDisplayInfo row and a scale on a spawn in game before putting them in m2/eq_race_model_overrides.txt
// (docs/m2-models.md "Creature models"). A debugging aid of Hailstone's; nothing is saved, the server is told nothing,
// and the spawn is drawn as its own again when the zone changes.
//
//   /debug_m2_creature_change <creaturedisplay> [scale]   draw it as that row, at that scale (1 when not given)
//   /debug_m2_creature_change off                         draw it as its own model again

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hailstone::app {

struct CreatureChange {
    bool off = false;          // put the spawn's own model back
    std::int32_t display = 0;  // a CreatureDisplayInfo row, 1 or more
    float scale = 1.0f;        // above 0
};

// The command's arguments, or nullopt with the reason in `error` (usage when nothing is given).
std::optional<CreatureChange> parse_creature_change(std::string_view args, std::string* error = nullptr);

} // namespace hailstone::app
