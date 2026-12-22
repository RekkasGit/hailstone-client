#pragma once

// The sun's shadow cascades in a frame (render/shadows.h ShadowCascadeCache), for the client and the viewer: what
// stands and moves in each kept map, which maps to draw and the frame's lighting. The caller records the drawing.
// Part of the Vulkan renderer's module: the client and the viewer make one through SceneServices and call it
// through its virtuals.

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "render/shadows.h"
#include "render/vk_context.h"

namespace hailstone::render {

class ActorRenderer;
class ObjectRenderer;
class ZoneRenderer;
struct SceneLighting;

class SunShadows {
public:
    virtual ~SunShadows() = default;
    // The cascades to draw this frame, a bit each; puts every cascade's view in `lighting` and its scissor in `vk`.
    // After the characters are posed and the objects prepared. `distance`: how far from the camera shadows are drawn;
    // `wind`: this frame's (SceneLighting::wind).
    virtual std::uint32_t plan(VkContext& vk, const ShadowCamera& camera, const glm::vec3& to_light, float distance,
                       const ZoneRenderer& zone, const ActorRenderer* actors, const ObjectRenderer* objects,
                       const glm::vec4& wind, SceneLighting& lighting);
    // No shadows drawn this frame, or what they show changed: every cascade is drawn afresh next time.
    virtual void invalidate() { cache_.invalidate(); }
    // How often each cascade was drawn so far, and why, to the log.
    virtual void log_redraws() const;

private:
    ShadowCascadeCache cache_;
    std::array<ShadowSettle, kShadowCascades> objects_{}; // the placed objects in each kept view
};

} // namespace hailstone::render
