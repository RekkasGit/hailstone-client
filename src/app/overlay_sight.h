#pragma once

// Whether a name plate or a chat bubble over a head is in sight of the camera, kept between frames
// (ClientApp::visible_head): a ray against the zone's collision (world_line_of_sight) is cast again only when the
// camera or the head has moved a quarter of a unit, a tenth of a second has passed, or the spawn or the collision
// changed. Name plates use it with a renderer module that does not test them against its scene depth
// (rhi::kDepthTestsPlates, which the Direct3D 12 module does, app/nameplate_module.h); chat bubbles with any renderer.
//
// The rays cast in a frame are capped (OverlaySightBudget): every plate in view was cast in the same frame, so they all
// fell due together (the camera moved a quarter of a unit) and were cast again together, a crowd's worth in one frame
// (5.6 ms in the Temple of Marr with Direct3D 12). Past the cap a plate keeps its last answer for a frame or two.

#include <cstdint>

#include <glm/glm.hpp>

namespace hailstone::app {

struct OverlaySight {
    std::uint64_t incarnation = 0, checked_ms = 0;
    std::uint32_t revision = 0;
    glm::vec3 camera{0.0f}, head{0.0f};
    bool visible = false;
};

// Whether `sight` is to be cast again for this spawn (`incarnation`), the collision's `revision`, the clock `time` in
// milliseconds, the camera and the head.
inline bool overlay_sight_due(const OverlaySight& sight, std::uint64_t incarnation, std::uint32_t revision,
                              std::uint64_t time, const glm::vec3& camera, const glm::vec3& head) {
    const auto moved = [](const glm::vec3& a, const glm::vec3& b) {
        const glm::vec3 delta = a - b;
        return glm::dot(delta, delta) > 0.0625f;
    };
    return sight.incarnation != incarnation || sight.revision != revision || time < sight.checked_ms ||
           time - sight.checked_ms >= 100 || moved(sight.camera, camera) || moved(sight.head, head);
}

// The rays a frame may cast (kOverlaySightsPerFrame): begin() at the frame's first plate, take() before each cast.
inline constexpr std::uint32_t kOverlaySightsPerFrame = 24;
class OverlaySightBudget {
public:
    void begin(std::uint32_t rays = kOverlaySightsPerFrame) { left_ = rays; }
    bool take() {
        if (!left_) return false;
        --left_;
        return true;
    }
    std::uint32_t left() const { return left_; }

private:
    std::uint32_t left_ = kOverlaySightsPerFrame;
};

// The answer for `sight` this frame: cast again (`cast`, the ray) when it is due and the frame has a ray left;
// else its last answer, none for a spawn it was not cast for.
template <class Cast>
bool overlay_sight(OverlaySight& sight, OverlaySightBudget& budget, std::uint64_t incarnation, std::uint32_t revision,
                   std::uint64_t time, const glm::vec3& camera, const glm::vec3& head, Cast&& cast) {
    if (overlay_sight_due(sight, incarnation, revision, time, camera, head) && budget.take())
        sight = {incarnation, time, revision, camera, head, cast()};
    return sight.incarnation == incarnation && sight.visible;
}

} // namespace hailstone::app
