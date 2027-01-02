#pragma once

// How the original client moves other spawns: a position update
// (OP_ClientUpdate, also OP_NPCMoveUpdate) is unpacked straight into the
// spawn's physics block, snapping its position and heading, and every frame
// PhysicsObject::Step and CollisionPass run for each other spawn whose last
// update is at most 12 s old.
//
// Follow the original exactly:
// unpack_physics @0x4ee6c0, Handle_OP_ClientUpdate @0x4b3d00 and
// 0x4877e0 (AdvanceSpawn), checked against the original's
// vectors (tests/movement_vectors_test.cpp).

#include <array>
#include <cstdint>
#include <span>

#include <glm/glm.hpp>

#include "net/spawn_position.h"

namespace hailstone::game::mechanics {

// Handle_OP_ClientUpdate @0x4b3d00's decisions for one update.
struct ClientUpdateInput {
    bool found = false;        // GetSpawnByID found the spawn
    bool has_mount = false;    // the spawn rides something (EQPlayer::GetMount)
    bool has_rider = false;    // something rides the spawn (PlayerBase_GetRider)
    bool in_game = false;      // CEverQuest +0x5c8 is 5
    bool local_player = false; // pinstLocalPlayer exists
    std::uint32_t now = 0;     // CDisplay +0x154
};
struct ClientUpdateResult {
    bool handled = false;        // returns 1
    bool request_spawn = false;  // OP 0x43a3 for the unknown id (and the local player's +0x268 stamped)
    bool unpack_rider = false;   // the spawn's own physics first (it rides): then its mount takes the update
    bool unpack = false;         // the update goes into the target (the spawn, or the mount it rides)
    bool stop = false;           // animation 66 in both fields: motion state 6, animation and delta bits cleared
};
// `last_request` is the local player's +0x268 (the last spawn request);
// `packed` is changed by the animation-66 stop as the original does.
ClientUpdateResult handle_client_update(const ClientUpdateInput& in, PackedPosition& packed,
                                        std::uint32_t& last_request);

inline constexpr std::uint32_t kSpawnStaleMs = 12000;    // AdvanceSpawn: no movement after 12 s without an update
inline constexpr std::uint32_t kSpawnRequestMs = 15000;  // at most one unknown-spawn request per 15 s

// 0x4877e0: whether a spawn other than the local and controlled
// players is stepped (PhysicsObject::Step and CollisionPass) this frame.
struct AdvanceInput {
    bool hidden = false;            // +0x1e54 or +0x1e55
    bool is_local = false;          // the spawn is the local player
    bool is_controlled = false;     // ... the controlled player
    bool controlled_by_player = false; // ... what the controlled player controls (+0x150)
    std::uint32_t ms_since_update = 0; // now - +0x11c0 (unsigned)
    bool corpse = false;            // PlayerClient::IsCorpse
    float speed_run = 0.0f;         // +0x7c
    float speed_z = 0.0f;           // +0x78
    bool force_move = false;        // 0xddf790
};
bool advance_spawn(const AdvanceInput& in);

// Another spawn's physics between updates, in world coordinates.
struct RemoteBody {
    glm::vec3 position{0.0f};
    glm::vec3 velocity{0.0f};   // world units per physics tick (50 ms): the update's deltas, then stepped
    float heading = 0.0f;       // 512ths
    float speed_heading = 0.0f; // heading units per tick (the update's turn rate)
    float speed_run = 0.0f;     // the update's animation field x 0.025
};

// PhysicsObject::Step for another spawn on the ground (the analysis's reading
// of Step): dt = min(elapsed_ms x 0.02, 3);
// the heading turns by speed_heading x dt; the velocity keeps c (0.625, the
// zone's AreaFriction; halved, PhysicsObject vf12 @0x59e030, for an NPC
// without a rider that moves sideways) and gains 0.8 x speed_run along the
// heading (vf3 @0x8d2040, ApplyFriction @0x8d2160); the position moves by
// velocity x dt. So the velocity starts at the update's deltas and settles at
// 0.8 x speed_run / (1 - c) per tick. Ice, gravity and the landing check are
// the caller's (the vertical speed is left alone).
// In a liquid, as GetEnvCoefficients @0x8d09d0 (which Step @0x8d11a0 calls for
// every spawn) takes it: a player whose `body_wet` is a liquid (5 to 10) is
// stepped with that liquid's acceleration and friction (liquid_coefficients),
// as the local body is. An NPC (type 1) keeps the ground's: the original asks
// it this->vf9 (@0x59dfe0), which holds for every spawn but the controlled
// player. The caller passes `body_wet` only in the fly modes that take a
// liquid's (0, 2 and 5; WorldState::smooth). Hailstone leaves out zone 222's
// own water (0.02 and 0.85 for BodyWet 5) and, as for every remote spawn, the
// push's vertical part (docs/mechanics.md "Stopping").
void step_remote_spawn(RemoteBody& body, float elapsed_ms, bool npc, std::uint8_t body_wet = 0);

} // namespace hailstone::game::mechanics
