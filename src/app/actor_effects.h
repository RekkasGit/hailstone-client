#pragma once

// What the actors' effects (app/actor_emitters.h, app/actor_glows.h) read of the actors as drawn, from whichever
// renderer drew them: Vulkan's render::ActorRenderer or Direct3D 12's render::PortableActors. Both answer from the
// pose the frame drew, so an item's fire or glow hangs from the same bone in either.

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "app/actor_emitters.h"
#include "app/actor_glows.h"

namespace hailstone::game { struct WorldState; }
namespace hailstone::render { class ActorRenderer; class PortableActors; }

namespace hailstone::app {

class EffectActors {
public:
    virtual ~EffectActors() = default;
    struct Drawn {
        const assets::CharacterMesh* mesh = nullptr; // the dressed mesh: its emitters and glows
        bool standing = false;                        // render::ActorRenderer::drawn_standing
        float alpha = 1.0f;
        bool hands = false; // the hidden local body in first person: its hands alone (ActorEmitters::Actor::hands_only)
    };
    // False when the spawn was not drawn with a dressed mesh.
    virtual bool drawn(std::uint32_t id, Drawn& out) const = 0;
    // Where it was last drawn: the model origin and a generous radius.
    virtual bool bounds(std::uint32_t id, glm::vec3& center, float& radius) const = 0;
    // ActorEmitters::BoneWorld, ActorEmitters::Playing and ActorGlows::DrawnClip for an actor.
    virtual bool bone(std::uint32_t id, int bone, glm::mat4& world) const = 0;
    virtual bool playing(std::uint32_t id, std::string_view code, float& time) const = 0;
    virtual bool clip(std::uint32_t id, const assets::AnimationClip*& clip, float& time, bool& loop, float& scale,
                      std::optional<assets::SequenceBlend>& from) const = 0;
};

class VulkanEffectActors final : public EffectActors {
public:
    explicit VulkanEffectActors(const render::ActorRenderer& actors) : actors_(actors) {}
    bool drawn(std::uint32_t id, Drawn& out) const override;
    bool bounds(std::uint32_t id, glm::vec3& center, float& radius) const override;
    bool bone(std::uint32_t id, int bone, glm::mat4& world) const override;
    bool playing(std::uint32_t id, std::string_view code, float& time) const override;
    bool clip(std::uint32_t id, const assets::AnimationClip*& clip, float& time, bool& loop, float& scale,
              std::optional<assets::SequenceBlend>& from) const override;

private:
    const render::ActorRenderer& actors_;
};

// Direct3D 12's. It keeps no first-person hand pose: the hidden local body is not drawn, so in first person its
// items' effects do not show (docs/graphics.md "Direct3D 12").
class PortableEffectActors final : public EffectActors {
public:
    explicit PortableEffectActors(const render::PortableActors& actors) : actors_(actors) {}
    bool drawn(std::uint32_t id, Drawn& out) const override;
    bool bounds(std::uint32_t id, glm::vec3& center, float& radius) const override;
    bool bone(std::uint32_t id, int bone, glm::mat4& world) const override;
    bool playing(std::uint32_t id, std::string_view code, float& time) const override;
    bool clip(std::uint32_t id, const assets::AnimationClip*& clip, float& time, bool& loop, float& scale,
              std::optional<assets::SequenceBlend>& from) const override;

private:
    const render::PortableActors& actors_;
};

// This frame's actors that have emitters (`emitters`) or glows (`glows`), from the world's spawns as `actors` drew
// them; both lists are replaced. `in_view` (ActorEmitters::Actor::in_view) is asked of every one but the hands.
void collect_effect_actors(const game::WorldState& world, const EffectActors& actors,
                           const std::function<bool(std::uint32_t id)>& in_view,
                           std::vector<ActorEmitters::Actor>& emitters, std::vector<ActorEmitters::Actor>& glows);

} // namespace hailstone::app
