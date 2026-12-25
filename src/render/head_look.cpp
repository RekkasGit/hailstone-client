#include "render/head_look.h"

#include <algorithm>
#include <cmath>
#include <string_view>

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "assets/character.h"
#include "game/world_state.h"
#include "render/corpse_pose.h"

namespace hailstone::render {
namespace {

namespace lim = head_look_limits;

// Spawn::player_state's aggressive flags (+0x14c 0x4 / 0x8, as spawn_pack_state reads them).
constexpr std::uint32_t kAggressive = 0xcu;

const game::Spawn* find_spawn(const game::WorldState& world, std::uint32_t id) {
    if (!id) return nullptr;
    const auto it = world.spawns.find(id);
    return it == world.spawns.end() ? nullptr : &it->second;
}

bool alive(const game::Spawn& s) { return !spawn_dead(s.is_corpse, s.stand_state); }

// A critically damped spring (the closed form of Game Programming Gems 4's SmoothCD), its speed capped.
void ease(float& x, float& speed, float target, float dt) {
    const float omega = 2.0f / lim::kSmoothSeconds;
    const float f = omega * dt;
    const float e = 1.0f / (1.0f + f + 0.48f * f * f + 0.235f * f * f * f);
    const float change = x - target;
    const float temp = (speed + omega * change) * dt;
    const float before = x;
    speed = (speed - omega * temp) * e;
    x = target + (change + temp) * e;
    const float most = lim::kMaxSpeed * dt;
    if (std::abs(x - before) > most) {
        x = before + std::copysign(most, x - before);
        speed = std::copysign(lim::kMaxSpeed, x - before);
    }
}

// How far round from the body's front (horizontal) `to` is, radians.
float round_from(const glm::vec3& front, const glm::vec3& to) {
    const glm::vec2 f(front), t(to);
    if (glm::dot(f, f) < 1e-12f || glm::dot(t, t) < 1e-12f) return 0.0f;
    return std::abs(std::atan2(f.x * t.y - f.y * t.x, glm::dot(f, t)));
}

// A bone's name past the model's code, without its _TRACK.
std::string_view tag_of(std::string_view name) {
    if (name.size() > 3) name.remove_prefix(3);
    if (name.ends_with("_TRACK")) name.remove_suffix(6);
    return name;
}

// Turns `m` by `r` about the point `pivot` (all in the model's space).
glm::mat4 about(const glm::mat4& m, const glm::quat& r, const glm::vec3& pivot) {
    const glm::mat4 turn = glm::translate(glm::mat4(1.0f), pivot) * glm::mat4_cast(r) *
                           glm::translate(glm::mat4(1.0f), -pivot);
    return turn * m;
}

} // namespace

std::uint32_t head_look_at(std::uint32_t id, const game::WorldState& world, const HeadLookTargets& targets) {
    const game::Spawn* self = find_spawn(world, id);
    if (!self || !alive(*self)) return 0;
    std::uint32_t at = 0;
    if (id == world.player_id) {
        at = world.target_id;
    } else if (id == world.target_id && targets.target_of_target) {
        at = targets.target_of_target;
    } else if (id == targets.pet && targets.pet_target) {
        at = targets.pet_target;
    } else if (id == world.target_id && (self->player_state & kAggressive) == 0) {
        at = world.player_id;
    }
    if (at == id || !find_spawn(world, at)) return 0;
    return at;
}

bool head_look_in_sight(HeadLookState& st, std::uint32_t at, const glm::vec3& from, const glm::vec3& to, float dt,
                        const HeadLookTargets& targets) {
    if (!targets.in_sight) return true;
    st.sight_wait -= dt;
    if (at != st.sight_at || st.sight_wait <= 0.0f) {
        st.sight_at = at;
        st.sight_wait = lim::kSightEvery;
        st.sight_clear = targets.in_sight(from, to);
    }
    return st.sight_clear;
}

glm::vec3 head_look_eye(const game::Spawn& s) {
    const glm::vec3 at = s.display_valid ? s.display_position : s.position;
    return at + glm::vec3(0.0f, 0.0f, s.heights.view_height - s.heights.avatar_height);
}

std::uint32_t head_near_at(HeadLookState& st, std::uint32_t id, const game::WorldState& world,
                           const glm::vec3& front) {
    const game::Spawn* self = find_spawn(world, id);
    if (!self || !self->is_npc || !alive(*self) || (self->player_state & kAggressive)) return st.near_at = 0;
    const glm::vec3 eye = head_look_eye(*self);
    if (st.near_at) {
        const game::Spawn* at = find_spawn(world, st.near_at);
        if (at && !at->is_npc && alive(*at)) {
            const glm::vec3 to = head_look_eye(*at) - eye;
            if (glm::length(to) <= lim::kNearKeep && round_from(front, to) <= lim::kReleaseYaw) return st.near_at;
        }
        st.near_at = 0;
    }
    // The nearest player character in front, within reach.
    float best = lim::kNearRange;
    for (const auto& [other_id, other] : world.spawns) {
        if (other_id == id || other.is_npc || !alive(other)) continue;
        const glm::vec3 to = head_look_eye(other) - eye;
        const float d = glm::length(to);
        if (d > best || round_from(front, to) > lim::kMaxYaw) continue;
        best = d;
        st.near_at = other_id;
    }
    return st.near_at;
}

bool find_head_look_bones(const assets::CharacterModel& model, std::int32_t& neck, std::int32_t& head) {
    neck = head = -1;
    if (model.eqg || !model.live_bones.empty()) return false;
    // Luclin's names (and the creatures that share them, the skeletons'), then the old-world ones.
    int h = model.find_bone("HEHEAD_TRACK");
    if (h < 0) h = model.find_bone("HE_TRACK");
    if (h < 0 || static_cast<std::size_t>(h) >= model.parents.size()) return false;
    const std::int32_t parent = model.parents[static_cast<std::size_t>(h)];
    if (parent < 0 || static_cast<std::size_t>(parent) >= model.bone_names.size()) return false;
    // The tag past the model's code: NENECK (Luclin), NENECK02 (the froglok's second neck bone), NE, NE2, NE20 (the
    // old-world rigs). A head on the chest or the pelvis (a spider's, a fish's) is its body's front: it does not turn.
    if (!tag_of(model.bone_names[static_cast<std::size_t>(parent)]).starts_with("NE")) return false;
    neck = parent;
    head = h;
    return true;
}

bool prepare_head_look(HeadLookState& st, const assets::CharacterModel& model) {
    if (st.model != &model) {
        st = {};
        st.model = &model;
        if (find_head_look_bones(model, st.neck, st.head)) {
            const auto rest = model.clips.find("");
            if (rest != model.clips.end()) {
                std::vector<assets::BonePose> local;
                std::vector<glm::mat4> world;
                model.sample_local(rest->second, 0.0f, true, local);
                model.compose(local, world);
                if (static_cast<std::size_t>(st.head) < world.size())
                    st.head_rest = glm::vec3(world[static_cast<std::size_t>(st.head)][3]);
            }
        }
    }
    return st.head >= 0;
}

void step_head_look(HeadLookState& st, const std::optional<glm::vec3>& aim, float dt) {
    float want_yaw = 0.0f, want_pitch = 0.0f;
    if (aim && glm::dot(*aim, *aim) > 1e-8f) {
        const float yaw = std::atan2(aim->y, aim->x);
        const float pitch = std::atan2(aim->z, std::hypot(aim->x, aim->y));
        st.engaged = std::abs(yaw) <= (st.engaged ? lim::kReleaseYaw : lim::kMaxYaw);
        if (st.engaged) {
            want_yaw = std::clamp(yaw, -lim::kMaxYaw, lim::kMaxYaw);
            want_pitch = std::clamp(pitch, -lim::kMaxPitchDown, lim::kMaxPitchUp);
        }
    } else {
        st.engaged = false;
    }
    if (dt <= 0.0f) return;
    ease(st.yaw, st.yaw_speed, want_yaw, dt);
    ease(st.pitch, st.pitch_speed, want_pitch, dt);
    // Back ahead and at rest: exactly none, so the pose is the clip's own again.
    constexpr float kSettled = 1e-4f;
    if (!st.engaged && std::abs(st.yaw) < kSettled && std::abs(st.pitch) < kSettled &&
        std::abs(st.yaw_speed) < kSettled && std::abs(st.pitch_speed) < kSettled)
        st.yaw = st.pitch = st.yaw_speed = st.pitch_speed = 0.0f;
}

HeadLook head_look_pose(const HeadLookState& st) {
    HeadLook look;
    if (st.head < 0 || (st.yaw == 0.0f && st.pitch == 0.0f)) return look;
    look.neck = st.neck;
    look.head = st.head;
    look.yaw = st.yaw;
    look.pitch = st.pitch;
    return look;
}

void apply_head_look(const assets::CharacterModel& model, const HeadLook& look, std::vector<glm::mat4>& world) {
    if (!look.active()) return;
    const std::size_t n = std::min(world.size(), model.parents.size());
    const auto head = static_cast<std::size_t>(look.head);
    if (head >= n) return;
    // The head and every bone under it (CharacterModel::order lists parents before children).
    thread_local std::vector<std::uint8_t> under;
    under.assign(n, 0);
    under[head] = 1;
    // A jaw hung from the neck beside the head (the wolf's) is the head's too; the neck's other children (a Luclin
    // model's clavicles) are not.
    if (look.neck >= 0 && static_cast<std::size_t>(look.neck) < n)
        for (std::size_t b = 0; b < n; ++b)
            if (model.parents[b] == look.neck && b < model.bone_names.size() &&
                tag_of(model.bone_names[b]).starts_with("JA"))
                under[b] = 1;
    for (const auto b : model.order)
        if (b < n && b != head && model.parents[b] >= 0 && static_cast<std::size_t>(model.parents[b]) < n &&
            under[static_cast<std::size_t>(model.parents[b])])
            under[b] = 1;

    // Pitch about the side axis (+Y; turning +X up is a negative turn about it), then yaw about +Z.
    const glm::quat turn = glm::angleAxis(look.yaw, glm::vec3(0.0f, 0.0f, 1.0f)) *
                           glm::angleAxis(-look.pitch, glm::vec3(0.0f, 1.0f, 0.0f));
    glm::quat head_turn = turn;
    if (look.neck >= 0 && static_cast<std::size_t>(look.neck) < n) {
        const auto neck = static_cast<std::size_t>(look.neck);
        const glm::quat neck_turn = glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), turn, head_look_limits::kNeckShare);
        const glm::vec3 pivot(world[neck][3]);
        world[neck] = about(world[neck], neck_turn, pivot);
        for (std::size_t b = 0; b < n; ++b)
            if (under[b]) world[b] = about(world[b], neck_turn, pivot);
        // The head takes the rest, so the whole turn is `turn`.
        head_turn = turn * glm::inverse(neck_turn);
    }
    const glm::vec3 pivot(world[head][3]);
    for (std::size_t b = 0; b < n; ++b)
        if (under[b]) world[b] = about(world[b], head_turn, pivot);
}

} // namespace hailstone::render
