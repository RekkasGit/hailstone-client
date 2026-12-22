#include "app/actor_effects.h"

#include "game/world_state.h"
#include "render/actor_renderer.h"
#include "render/portable_actors.h"

namespace hailstone::app {

bool VulkanEffectActors::drawn(std::uint32_t id, Drawn& out) const {
    if (const auto* hands = actors_.hand_pose(id)) {
        out = {hands->mesh, render::ActorRenderer::standing(*hands), 1.0f, true};
        return out.mesh != nullptr;
    }
    out = {actors_.drawn_mesh(id), actors_.drawn_standing(id), actors_.drawn_alpha(id), false};
    return out.mesh != nullptr;
}

bool VulkanEffectActors::bounds(std::uint32_t id, glm::vec3& center, float& radius) const {
    return actors_.spawn_bounds(id, center, radius);
}

bool VulkanEffectActors::bone(std::uint32_t id, int bone, glm::mat4& world) const {
    return actors_.effect_bone(id, bone, world);
}

bool VulkanEffectActors::playing(std::uint32_t id, std::string_view code, float& time) const {
    if (const auto* hands = actors_.hand_pose(id)) return render::ActorRenderer::playing(*hands, code, time);
    return actors_.drawn_playing(id, code, time);
}

bool VulkanEffectActors::clip(std::uint32_t id, const assets::AnimationClip*& clip, float& time, bool& loop,
                              float& scale, std::optional<assets::SequenceBlend>& from) const {
    return actors_.drawn_clip(id, clip, time, loop, scale, from);
}

bool PortableEffectActors::drawn(std::uint32_t id, Drawn& out) const {
    // PortableActors draws every actor opaque (no fade), as its draws do.
    out = {actors_.drawn_mesh(id), actors_.drawn_standing(id), 1.0f, false};
    return out.mesh != nullptr;
}

bool PortableEffectActors::bounds(std::uint32_t id, glm::vec3& center, float& radius) const {
    return actors_.spawn_bounds(id, center, radius);
}

bool PortableEffectActors::bone(std::uint32_t id, int bone, glm::mat4& world) const {
    return actors_.drawn_bone(id, bone, world);
}

bool PortableEffectActors::playing(std::uint32_t id, std::string_view code, float& time) const {
    return actors_.drawn_playing(id, code, time);
}

bool PortableEffectActors::clip(std::uint32_t id, const assets::AnimationClip*& clip, float& time, bool& loop,
                                float& scale, std::optional<assets::SequenceBlend>& from) const {
    return actors_.drawn_clip(id, clip, time, loop, scale, from);
}

void collect_effect_actors(const game::WorldState& world, const EffectActors& actors,
                           const std::function<bool(std::uint32_t id)>& in_view,
                           std::vector<ActorEmitters::Actor>& emitters, std::vector<ActorEmitters::Actor>& glows) {
    emitters.clear();
    glows.clear();
    EffectActors::Drawn d;
    for (const auto& [id, spawn] : world.spawns) {
        if (!actors.drawn(id, d) || (d.mesh->emitters.empty() && d.mesh->glows.empty())) continue;
        ActorEmitters::Actor actor{id, d.mesh, d.standing, d.alpha, d.hands || !in_view || in_view(id),
                                   spawn.particle_radius, spawn.incarnation, d.hands};
        if (!d.mesh->emitters.empty()) emitters.push_back(actor);
        if (!d.mesh->glows.empty()) glows.push_back(actor);
    }
}

} // namespace hailstone::app
