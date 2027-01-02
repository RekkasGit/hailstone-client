#include "app/gamepad_alerts.h"

#include <algorithm>

#include "app/lua_ui_values.h"
#include "core/ascii_case.h"
#include "game/spa_ids.h"
#include "connection/game_connection.h"

namespace hailstone::app {
namespace {

int pool_percent(std::int64_t current, std::int64_t maximum) {
    if (maximum <= 0) return -1;
    return ui_percent(std::clamp<std::int64_t>(current, 0, maximum), maximum);
}

bool crowd_controlled(const net::GameConnection& conn) {
    if (conn.stunned()) return true;
    for (const auto& buff : conn.spell_state().buffs) {
        if (buff.empty()) continue;
        const auto* spell = conn.spell_table().get(buff.spell);
        if (!spell || spell->beneficial()) continue;
        if (spell->has_effect(game::SPA_ENTHRALL) || spell->has_effect(game::SPA_CHARM) ||
            spell->has_effect(game::SPA_FEAR) || spell->has_effect(game::SPA_ROOT) ||
            spell->has_effect(game::SPA_SILENCE)) return true;
    }
    return false;
}

} // namespace

bool is_pad_tell(const net::ChatEvent& event, std::string_view player) {
    // The incoming flag is independent of text-to-speech settings. UCS tells share Kind::Other with channels.
    using K = net::ChatEvent::Kind;
    return event.speech.incoming && !event.from_code && event.group.empty() &&
           (event.kind == K::Tell || (event.kind == K::Other && event.presentation.channel == 7)) &&
           !event.presentation.speaker.empty() && !iequals(event.presentation.speaker, player);
}

game::PadAlertSnapshot read_pad_alerts(net::GameConnection& conn, bool ready, bool tell,
                                      const game::PadAlertSettings* settings) {
    using A = game::PadAlert;
    game::PadAlertSnapshot out;
    const auto events = conn.take_player_events();
    out.ready = ready && conn.state() == net::ConnectionState::InZone && conn.in_zone_before_exit() &&
                !conn.waiting_for_port() && !conn.zone_change_pending();
    if (!out.ready || !settings) return out;
    const auto& status = conn.player_status();
    const auto hp = conn.own_hp();
    out.dead = status.dead;
    out.health = pool_percent(hp.cur, hp.max);
    out.mana = pool_percent(status.mana, status.max_mana);
    if (!status.dead && settings->enabled(static_cast<std::size_t>(A::CrowdControl)))
        out.crowd_control = crowd_controlled(conn);

    const auto& group = conn.group();
    if (!status.dead && group.active && settings->enabled(static_cast<std::size_t>(A::GroupHealth))) {
        std::size_t count = 0;
        for (const auto& member : group.slots) {
            if (count == out.group.size()) break;
            if (member.name.empty() || member.offline) continue;
            const auto* spawn = conn.group_member_spawn(member);
            if (!spawn || spawn->is_corpse || spawn->id == conn.world().player_id) continue;
            // The gauge uses the spawn percentage first. Never send a group-vitals request for an alert.
            int health = spawn->hp_known ? spawn->hp_percent : -1;
            if (health < 0) {
                if (const auto* v = conn.group_vital(spawn->id)) health = pool_percent(v->hp.current, v->hp.maximum);
            }
            if (health >= 0 && health <= 100) out.group[count++] = {spawn->id, health};
        }
    }

    const auto set = [&](A alert, bool on) { out.events.set(static_cast<std::size_t>(alert), on); };
    set(A::Interrupt, events.interrupted);
    set(A::Fizzle, events.fizzled);
    set(A::Attacked, events.attacked);
    set(A::GroupInvite, events.group_invite && !group.inviter.empty());
    set(A::RaidInvite, events.raid_invite && !conn.raid().inviter.empty());
    set(A::Tell, tell);
    set(A::Resurrection, events.resurrection);
    set(A::Level, events.level_up);
    set(A::Achievement, events.achievement);
    set(A::RareLoot, events.artifact_looted);
    set(A::Fishing, events.fish_caught);
    return out;
}

} // namespace hailstone::app
