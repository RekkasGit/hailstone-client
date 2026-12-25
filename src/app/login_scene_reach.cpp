#include "app/login_scene_reach.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

#include "assets/character.h"
#include "render/actor_draw.h"
#include "render/actor_layers.h"

namespace hailstone::app {

namespace {
constexpr int kSamples = 8;
} // namespace

std::optional<LoginSceneReach> login_scene_reach(const render::ActorDraw& actor, const assets::CharacterMesh& dressed,
                                                 const assets::AnimationClip* idle) {
    if (!actor.model || !idle || dressed.vertices.empty()) return std::nullopt;
    const assets::CharacterModel& model = *actor.model;
    const glm::mat4 instance = render::actor_draw_matrix(actor);
    const float duration = idle->duration_seconds();
    std::vector<assets::BonePose> local, previous;
    std::vector<glm::mat4> world;
    LoginSceneReach out{glm::vec2(std::numeric_limits<float>::max()),
                        glm::vec2(std::numeric_limits<float>::lowest())};
    bool any = false;
    for (int i = 0; i < kSamples; ++i) {
        render::ActorDraw draw = actor;
        draw.clip = idle;
        draw.time = duration * static_cast<float>(i) / static_cast<float>(kSamples);
        draw.loop = true;
        draw.previous_clip = nullptr;
        draw.previous_time = 0.0f;
        draw.previous_loop = true;
        draw.blend = 1.0f;
        draw.upper_clip = nullptr;
        draw.upper_previous_clip = nullptr;
        draw.upper_blend = 1.0f;
        draw.bone_groups = nullptr;
        render::pose_actor(model, render::actor_pose_input(draw), local, previous, world);
        model.skin(world);
        assets::CharacterMesh::PoseClock clock;
        clock.time_ms = draw.global_ms;
        clock.camera_view = draw.camera_view ? &*draw.camera_view : nullptr;
        clock.instance = instance;
        if (!dressed.append_skin_bones(world, dressed.posed.empty() ? nullptr : &clock)) return std::nullopt;
        for (const assets::SkinnedVertex& v : dressed.vertices) {
            glm::mat4 skin(0.0f);
            bool bound = false;
            for (std::size_t k = 0; k < v.bones.size(); ++k) {
                const float w = v.weights[static_cast<glm::length_t>(k)];
                if (k > 0 && !(w > 0.0f)) continue;
                const std::size_t bone = v.bones[k];
                if (bone < world.size()) {
                    skin += world[bone] * w;
                    bound = true;
                }
            }
            if (!bound) continue;
            const glm::vec3 p = glm::vec3(instance * skin * glm::vec4(v.position, 1.0f));
            out.lo = glm::min(out.lo, glm::vec2(p.x, p.y));
            out.hi = glm::max(out.hi, glm::vec2(p.x, p.y));
            any = true;
        }
    }
    if (!any) return std::nullopt;
    return out;
}

} // namespace hailstone::app
