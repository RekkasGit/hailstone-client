#pragma once

// The player's body and the rules each game step runs on it, shared by the window (ClientApp::update_player) and a
// box (app/box_app.h), which steps the same body with nothing drawn (docs/research/headless-boxes.md, step 1a-2).
// Moved here from ClientApp in stages: the body's state, /nav's frame and steering, fitting the body to the spawn,
// the zone-in placement, the step's report to the connection with its zone lines, and DoTeleport / DoTeleportB.
// What only a window has (the camera, sounds, the renderer's animations, the isometric view) stays in ClientApp.

#include <cstdint>
#include <optional>
#include <string>

#include <glm/glm.hpp>

#include "app/navigator.h"
#include "app/player_movement.h"
#include "game/zone_lines.h"
#include "game/zoning.h"

namespace hailstone::assets { class ZoneRegions; }
namespace hailstone::game { class CollisionMesh; struct Spawn; }
namespace hailstone::net { class GameConnection; }

namespace hailstone::app {

class PlayerStep {
public:
    // The body. ClientApp names these as its own members (movement_, feet_, yaw_ ...), references to these.
    PlayerMovement movement;
    glm::vec3 feet{0.0f};
    float yaw = 0.0f, pitch = 0.0f;
    float floor_offset = 0.0f;             // AvatarHeight: the spawn's z is the feet plus this
    game::ZoneLineTrigger zone_line;
    glm::vec3 last_velocity{0.0f};         // the last step's SpeedX/Y/Z (hide checks)
    float last_speed_run = 0.0f;           // the last step's SpeedRun (+0x7c, /follow's bands)
    std::uint8_t body_wet = 0, head_wet = 0; // the last step's BodyWet (+0xa2) and HeadWet

    // The zone-in (CreatePlayerActor): the body placed at the player's spawn, moved into the world's regions as the
    // original's in-world test does, else to the zone's safe point. False when the player has no spawn yet.
    bool enter_zone(const net::GameConnection& conn, const assets::ZoneRegions* regions);

    // What /nav steers by this step (app/navigator.h): last step's place, water and breath.
    Navigator::Frame nav_frame(const net::GameConnection& conn, double now, bool player_input) const;
    // /nav's steering for this step into the keys and the heading. True when it set the look pitch (the window's
    // wheel camera then drops its pitch offset).
    bool apply_nav(net::GameConnection& conn, Navigator& nav, const Navigator::Frame& frame, MovementKeys& keys);

    // AvatarHeight, the sweep radius and the race follow the controlled spawn (a size change, an illusion, a mount).
    void fit_body(const game::Spawn& controlled);

    // After the movement update: the step's result goes to the connection (the environment, what the body stands
    // on, the switch it touches, the position report), then underworld recovery and the zone lines (CheckRegionChange
    // -> DoTeleport). `feet` must hold the step's final place first (the window may hold it on a boat's deck).
    // `controlled` says another body is driven (a mount ridden, an Eye): its motion goes out under the rider's id.
    void report(net::GameConnection& conn, const PlayerMovement::Frame& frame, const assets::ZoneRegions* regions,
                const game::CollisionMesh* collision, bool controlled);

    // DoTeleportB on the player (game/zoning.h): within the zone the body is moved here and nothing is sent; to
    // another zone, MoveToZone. `zone_line_position` is where a zone line was crossed (its position goes to the
    // server). The window's own wrapper handles an Eye's body.
    bool teleport_b(net::GameConnection& conn, const game::CollisionMesh* collision, const game::TeleportBArgs& a,
                    const char* what, std::optional<glm::vec3> zone_line_position = std::nullopt);
    // DoTeleport for the zone line whose region text is `text`.
    void region_teleport(net::GameConnection& conn, const game::CollisionMesh* collision, const std::string& text);
};

} // namespace hailstone::app
