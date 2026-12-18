#include "app/player_step.h"

#include <algorithm>
#include <array>
#include <bit>

#include "assets/regions.h"
#include "core/log.h"
#include "game/collision.h"
#include "game/coords.h"
#include "game/mechanics/collision_movement.h"
#include "game/spawn_heights.h"
#include "net/game_connection.h"

namespace hailstone::app {

bool PlayerStep::enter_zone(const net::GameConnection& conn, const assets::ZoneRegions* regions) {
    const game::Spawn* me = conn.world().player();
    if (!me) return false;
    // AvatarHeight (+0x138): EQPlayer::SetHeights' moddat.ini ROffset (3.125 for the player races, which have
    // none) times the classic model scale (size x 0.2); the spawn's z is the feet plus this. (Measuring it from
    // the server's z over the floor kept any offset a saved position carried, and the collision sphere sits on it.)
    // CreatePlayerActor's in-world test: the spawn's position (its own OP_ZoneEntry record), raised by 2 up to four
    // times while it is outside the world's regions, else the zone's safe point; no horizontal push-out. The
    // feet are AvatarHeight below it (game/spawn_heights.h); the first landing check stands it on the floor.
    glm::vec3 position = me->position;
    if (regions && !regions->empty()) {
        std::array<float, 3> safe{position.x, position.y, position.z};
        if (const auto& nz = conn.zone_info()) {
            glm::vec3 sp = game::server_to_world({nz->safe_x, nz->safe_y, nz->safe_z});
            safe = {sp.x, sp.y, sp.z};
        }
        auto placed = game::place_in_world({position.x, position.y, position.z}, safe, [&](const std::array<float, 3>& p) {
            return regions->in_world(glm::vec3(p[0], p[1], p[2]));
        });
        if (placed[2] != position.z || placed[0] != position.x)
            log::info("zone-in: ({:.2f} {:.2f} {:.2f}) is outside the world; placed at ({:.2f} {:.2f} {:.2f})", position.x,
                      position.y, position.z, placed[0], placed[1], placed[2]);
        position = glm::vec3(placed[0], placed[1], placed[2]);
    }
    floor_offset = me->heights.avatar_height;
    feet = position - glm::vec3(0, 0, floor_offset);
    yaw = game::heading_to_yaw(me->heading);
    pitch = 0.0f;
    movement.reset(feet, yaw);
    zone_line.reset();
    return true;
}

Navigator::Frame PlayerStep::nav_frame(const net::GameConnection& conn, double now, bool player_input) const {
    Navigator::Frame nf;
    const std::uint8_t stand = conn.player_status().stand_state;
    nf.feet = feet;
    nf.now = now;
    nf.can_move = !conn.interface_locked() && !conn.player_status().dead &&
                  (stand == net::kStandStanding || stand == net::kStandCrouching);
    nf.sitting = !conn.interface_locked() && !conn.player_status().dead && stand == net::kStandSitting;
    nf.player_input = player_input;
    nf.height = floor_offset;
    nf.swimming = body_wet >= 5;
    if (const game::Spawn* me = conn.world().player())
        nf.levitating = me->local_fly_mode == 2 || me->local_fly_mode == 5; // (its own movement's mode)
    nf.head_under = assets::is_water_type(head_wet);
    nf.velocity = last_velocity;
    nf.air = movement.max_air_supply() > 0
                 ? std::clamp(static_cast<float>(movement.air_supply()) / static_cast<float>(movement.max_air_supply()),
                              0.0f, 1.0f)
                 : 1.0f;
    return nf;
}

bool PlayerStep::apply_nav(net::GameConnection& conn, Navigator& nav, const Navigator::Frame& frame,
                           MovementKeys& keys) {
    // Navigation (app/navigator.h): /nav and /moveto steer as /follow does, by the heading and the movement keys,
    // so the walk keeps the movement rules. The player's own turn, move or strafe keys end it, as they end /follow.
    bool pitch_set = false;
    nav::SteerOutput steer = nav.frame(frame);
    if (steer.stand) conn.sit_toggle(); // (only ever asked while sitting: it stands up)
    if (steer.active) {
        yaw = steer.yaw;
        keys.forward = steer.forward;
        keys.jump = keys.jump || steer.jump;
        keys.strafe_left = steer.strafe < 0;
        keys.strafe_right = steer.strafe > 0;
        if (steer.pitch) {
            pitch = *steer.pitch;
            pitch_set = true;
        }
        if (steer.vertical_only && steer.pitch)
            keys.follow_swim = game::mechanics::SwimSteering{*steer.pitch * 256.0f / glm::pi<float>(), true};
    }
    if (steer.move_down) keys.move_down = true;
    return pitch_set;
}

void PlayerStep::fit_body(const game::Spawn& me) {
    // AvatarHeight follows the spawn's heights (OP_ChangeSize, an illusion, CreatePlayerActor's fix-up): the
    // spawn's z stays, so the feet move by the difference. The body is the controlled spawn: the player, or
    // the mount it rides (whose z it took when mounting, and gives back when getting off).
    if (me.heights.avatar_height != floor_offset) {
        movement.lift(floor_offset - me.heights.avatar_height);
        feet.z += floor_offset - me.heights.avatar_height;
        floor_offset = me.heights.avatar_height;
    }
    // The actor's sweep radius (game/mechanics/collision_movement.h: sweep_radius, a stand-in until the
    // model definition's +0x38 is read).
    float radius = game::mechanics::sweep_radius(game::mechanics::SweepRadiusSpawn{floor_offset, me.race});
    movement.set_collision_radius(radius);
    movement.set_race(me.race);
}

void PlayerStep::report(net::GameConnection& conn, const PlayerMovement::Frame& frame,
                        const assets::ZoneRegions* regions, const game::CollisionMesh* collision, bool controlled) {
    last_velocity = frame.velocity;
    last_speed_run = frame.speed_run;
    body_wet = frame.body_wet;
    head_wet = frame.head_wet;
    conn.set_player_environment(frame.feet_wet, frame.body_wet, frame.fly_mode);
    yaw = frame.yaw;
    // Riding: the body is the mount (pinstControlledPlayer), and the rider sits where it is (PhysicsObject::vf8);
    // DoMainLoop sends the mount's physics under the rider's id (@0x53e28b), which set_player_motion does.
    if (controlled)
        conn.set_controlled_motion(feet + glm::vec3(0, 0, floor_offset), game::yaw_to_heading(yaw), frame.velocity,
                                   frame.speed_run, frame.body_wet, frame.feet_wet, frame.colliding_type,
                                   frame.speed_heading);
    // +0x150: the vehicle the floor test stood on; the position goes out in its frame
    // (PackPlayerPositionUpdateOnVehicle).
    if (movement.standing_on() != conn.standing_on())
        log::debug("vehicle: standing on {} (was {})", movement.standing_on(), conn.standing_on());
    conn.set_standing_on(movement.standing_on());
    // +0x2d4 (the movement's pTouchingSwitch, game/mechanics/touching_switch.h): the trader stall check reads it.
    if (std::int32_t t = movement.touching_switch(); t >= 0) conn.set_touching_switch(static_cast<std::uint8_t>(t));
    else conn.set_touching_switch(std::nullopt);
    conn.set_player_motion(feet + glm::vec3(0, 0, floor_offset), game::yaw_to_heading(yaw), frame.velocity,
                           frame.moving);
    if (const auto recovery = conn.report_underworld_crossing()) teleport_b(conn, collision, *recovery,
                                                                            "underworld recovery");
    conn.set_air_supply(movement.air_supply());
    // Zone lines (game/zone_lines.h): CheckRegionChange -> DoTeleport (game/zoning.h).
    if (regions)
        if (auto text = zone_line.update(feet, *regions)) region_teleport(conn, collision, *text);
}

bool PlayerStep::teleport_b(net::GameConnection& conn, const game::CollisionMesh* collision,
                            const game::TeleportBArgs& a, const char* what,
                            std::optional<glm::vec3> zone_line_position) {
    const glm::vec3 pos = zone_line_position.value_or(feet + glm::vec3(0, 0, floor_offset)); // the player's +0x64..
    game::TeleportBPlayer p;
    p.x = pos.x;
    p.y = pos.y;
    p.z = pos.z;
    p.heading = game::yaw_to_heading(yaw);
    p.stand_state = conn.player_status().stand_state;
    p.zone = static_cast<std::int32_t>(conn.current_zone_dword());
    if (const game::Spawn* me = conn.world().player()) p.race = me->race;
    bool local = false;
    game::TeleportBHooks b;
    b.send_client_update = [&] {
        if (zone_line_position) conn.send_zone_line_position(*zone_line_position);
        else conn.send_position_now();
    };
    // Sample 2 goes with the OP_ClientUpdate send_client_update makes (GameConnection::send_position records it).
    b.position_sample = [&](int kind) {
        if (kind != game::kPositionUpdate) conn.record_position_sample(static_cast<std::uint32_t>(kind));
    };
    b.save_physics = [] {};
    b.floor_height = [&](float fx, float fy, float fz, int) -> double {
        local = true;
        auto f = collision ? collision->floor_below({fx, fy, fz}, 0.0f) : std::nullopt;
        return f ? static_cast<double>(*f) : static_cast<double>(game::kNoFloor);
    };
    b.update_actor = [] {};
    b.find_person_request = [&] { conn.find_person_request(); };
    b.rewind_reset = [] {};
    b.move_to_zone = [&](const game::MoveToZoneCall& m) { conn.move_to_zone(m); };
    bool ok = game::do_teleport_b(p, a, 5, b);
    if (ok && local) {
        // The same zone: the player is moved here; nothing is sent.
        feet = glm::vec3(p.x, p.y, p.z - floor_offset);
        yaw = game::heading_to_yaw(p.heading);
        movement.place(feet); // the body moves with it (else the next movement step puts the player back)
        log::info("{}: moved within the zone to ({:.1f}, {:.1f}, {:.1f})", what, p.x, p.y, p.z);
    }
    return ok;
}

void PlayerStep::region_teleport(net::GameConnection& conn, const game::CollisionMesh* collision,
                                 const std::string& text) {
    glm::vec3 pos = feet + glm::vec3(0, 0, floor_offset); // the player's +0x64.. (world x, y, z)
    const auto rows = conn.zone_point_rows();
    const std::uint32_t zone = conn.current_zone_dword();
    game::DoTeleportInput in;
    in.index = -1;
    in.point[0] = pos.x;
    in.point[1] = pos.y;
    in.point[2] = pos.z;
    in.waiting_for_port = conn.waiting_for_port() ? 1 : 0;
    game::DoTeleportHooks h;
    h.resolve = [&](std::int32_t index, bool& has_description) {
        has_description = true;
        float loc[3] = {pos.x, pos.y, pos.z};
        auto t = game::resolve_teleport_index(text, index, static_cast<std::int32_t>(zone), loc, rows);
        // A few zone pairs (34 <-> 10, 3 -> 4) translate the position into the destination's coordinates; it goes
        // to the server in the OP_ClientUpdate before the zone change. Change to a RoF2 rule: the original writes the
        // offset into the player's own position (+0x64), so a refused request left the player displaced in the old
        // zone (1044 units on 10 <-> 34); here the player stays where it crossed.
        pos = glm::vec3(loc[0], loc[1], loc[2]);
        log::info("zone line {}: {} zone {:#x} zone point {} index request {} ({:.1f}, {:.1f}, {:.1f}) heading {:.1f}", text,
                  t.ok ? "to" : "unresolved", t.found, t.zone_point, t.index_request, t.x, t.y, t.z, t.heading);
        return t;
    };
    h.teleport_b = [&](std::int32_t to_zone, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t heading) {
        game::TeleportBArgs a;
        a.zone = to_zone;
        a.x = std::bit_cast<float>(x);
        a.y = std::bit_cast<float>(y);
        a.z = std::bit_cast<float>(z);
        a.heading = std::bit_cast<float>(heading);
        a.reason = 0;
        a.arg8 = -1;
        a.arg9 = 0;
        return teleport_b(conn, collision, a, ("zone line " + text).c_str(), pos);
    };
    h.send_index_request = [&](std::int32_t zp) { conn.send_teleport_index_request(zp); };
    h.position_sample = [&](int kind, const float* point) {
        const glm::vec3 at = point ? glm::vec3(point[0], point[1], point[2]) : pos;
        conn.record_position_sample(static_cast<std::uint32_t>(kind), &at);
    };
    h.free_description = [] {};
    h.get_spell_affect = [](std::int32_t) { return 0; };
    h.remove_affect = [](std::int32_t, std::int32_t) {};
    game::do_teleport(in, h);
    if (in.waiting_for_port == 0 && conn.waiting_for_port()) conn.clear_waiting_for_port();
}

} // namespace hailstone::app
