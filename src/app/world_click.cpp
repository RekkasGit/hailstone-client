#include "app/world_click.h"

#include <string>
#include <vector>

#include "app/lua_ui.h"
#include "game/clicks.h"
#include "game/race_models.h"
#include "game/targeting.h"
#include "game/world_state.h"
#include "net/game_connection.h"

namespace hailstone::app {

void left_click_spawn(net::GameConnection& conn, UiApi* ui, std::uint32_t id, std::uint32_t* previous_target) {

    const auto& world = conn.world();
    auto it = world.spawns.find(id);
    if (it == world.spawns.end()) return;
    const game::Spawn& s = it->second;
    game::LeftClickInput in;
    in.click_lines = conn.client_option(game::ClientOption::LeftClickTargetHelp); // 0xde0d52
    std::uint32_t old = world.target_id;
    in.has_old_target = old != 0 && world.spawns.contains(old);
    in.old_target_is_clicked = old == id;
    in.spawn.is_local_player = id == world.player_id;
    in.spawn.type = s.is_corpse ? 2 : (s.is_npc ? 1 : 0);
    in.spawn.class_id = s.class_id;
    in.spawn.eb9 = s.gender;
    in.spawn.race = s.race;
    in.spawn.targetable = game::is_targetable(s);
    // Spawn virtual +0x58: PlayerClient_IsSmallBoatRace (race flag 0x01 without 0x02).
    in.spawn.virtual_58 = game::is_small_boat_race(s.race, s.gender);
    // PcClient_IsGuildmasterForMyClass: the spawn's class minus 19 is the player's.
    const game::Spawn* me = world.player();
    in.spawn.guildmaster_for_my_class = me && static_cast<int>(s.class_id) - 19 == static_cast<int>(me->class_id);
    in.cursor_holds_something = conn.inventory().cursor() || conn.held_coin();
    game::LeftClickResult r = game::left_clicked_on_player(in, game::guildmaster_string_id(s.class_id));
    if (!r.handled) return;
    if (r.save_old_target) if (previous_target) *previous_target = old; // CTargetManager +0x168
    if (r.target_is_clicked) conn.set_target(id);
    if (r.show_tip && ui) ui->activate_tip(0x22); // the interactive object's context tip (class 62)
    if (r.lines) {
        const auto& strings = conn.strings();
        std::vector<std::string> kind{strings.format(r.kind, {})};
        std::string first = r.named ? strings.format(0x1a7c, std::vector<std::string>{kind[0], game::display_name(s.name)})
                                    : strings.format(0x1a87, kind);
        conn.ui_message(first);
        conn.ui_message(strings.format(r.what, kind));
    }
    if (r.drop) conn.give_to(id); // CEverQuest::DropItemOrMoneyOnPlayer
}

} // namespace hailstone::app
