#include "game/mechanics/remote_spawns.h"

#include "game/mechanics/movement.h"
#include "game/mechanics/physics.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <optional>

namespace hailstone::game::mechanics {

ClientUpdateResult handle_client_update(const ClientUpdateInput& in, PackedPosition& packed,
                                        std::uint32_t& last_request) {
    ClientUpdateResult r;
    if (!in.found) {
        if (in.in_game && in.local_player && in.now - last_request >= kSpawnRequestMs) {
            last_request = in.now;
            r.request_spawn = true;
        }
        return r;
    }
    if (in.has_mount) {
        r.unpack_rider = true;
    } else if (in.has_rider) {
        r.handled = true; // a mount with a rider ignores its own updates
        return r;
    }
    r.stop = clear_stopped_motion(packed);
    r.unpack = true;
    r.handled = true;
    return r;
}

bool advance_spawn(const AdvanceInput& in) {
    if (in.hidden || in.is_controlled || in.is_local || in.controlled_by_player) return false;
    if (in.ms_since_update <= kSpawnStaleMs) return true;
    if (in.corpse) {
        if (in.speed_run == 0.0f) return in.speed_z != 0.0f; // at rest stays, falling moves
    }
    return in.force_move;
}

void step_remote_spawn(RemoteBody& b, float elapsed_ms, bool npc, std::uint8_t body_wet) {
    float dt = elapsed_ms * kTicksPerMs;
    if (!(dt <= kMaxStepTicks)) dt = kMaxStepTicks;
    b.heading = integrate_heading(b.heading, b.speed_heading, dt);
    float c = kGroundFriction;
    float accel = kGroundAcceleration;
    const std::optional<EnvCoefficients> liquid = npc ? std::nullopt : liquid_coefficients(body_wet);
    if (liquid) {
        c = liquid->friction_xy;
        accel = liquid->accel_xy;
    } else if (npc && !(b.velocity.x == 0.0f && b.velocity.y == 0.0f)) {
        c = c * 0.5f;
    }
    glm::vec2 push(0.0f);
    if (b.speed_run != 0.0f) {
        push.x = heading_cos(b.heading) * b.speed_run * accel;
        push.y = heading_sin(b.heading) * b.speed_run * accel;
    }
    glm::vec3& v = b.velocity;
    if (v.x != 0.0f) v.x = c * v.x;
    if (v.y != 0.0f) v.y = c * v.y;
    if (std::fabs(v.x) < FLT_EPSILON) v.x = 0.0f;
    if (std::fabs(v.y) < FLT_EPSILON) v.y = 0.0f;
    v.x = push.x + v.x;
    v.y = push.y + v.y;
    b.position.x = integrate_axis(b.position.x, v.x, dt);
    b.position.y = integrate_axis(b.position.y, v.y, dt);
}

} // namespace hailstone::game::mechanics
