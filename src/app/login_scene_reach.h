#pragma once

// The login screen's camera reach: the smallest and largest world x/y of a dressed character in its standing idle
// pose, sampled over the clip. The T-pose bounds are too wide and shift the character off the middle of the window.

#include <optional>

#include <glm/glm.hpp>

namespace hailstone {
namespace assets {
struct AnimationClip;
struct CharacterMesh;
} // namespace assets
namespace render {
struct ActorDraw;
} // namespace render
} // namespace hailstone

namespace hailstone::app {

struct LoginSceneReach {
    glm::vec2 lo, hi; // world x and y
};

// The mesh's vertices, weapons and shield included, posed at 8 equal moments of `idle` through `actor`'s model,
// placement, turn and scale. Nullopt without a model, a clip or vertices.
std::optional<LoginSceneReach> login_scene_reach(const render::ActorDraw& actor, const assets::CharacterMesh& dressed,
                                                 const assets::AnimationClip* idle);

} // namespace hailstone::app
