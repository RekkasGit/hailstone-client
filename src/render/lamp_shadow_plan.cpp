#include "render/lamp_shadow_plan.h"

#include <algorithm>

#include "assets/model.h"
#include "render/scene_lighting.h"

namespace hailstone::render {

std::uint32_t lamp_map_number(std::uint32_t size, std::uint64_t epoch) {
    // PointShadows::map starts at 0, as a map never made: the number of a map that is made is never 0.
    const auto number = static_cast<std::uint32_t>((epoch * 2654435761u) ^ (std::uint64_t{size} << 20));
    return number ? number : 1u;
}

void LampShadowPlan::plan(PointShadows& shadows, std::uint32_t slots, std::uint32_t size, std::uint64_t epoch,
                          std::span<const assets::PointLight> lights, const glm::vec3& camera, float dt,
                          const Daylight& sky, std::uint64_t texture_ms, SceneLighting& lighting) {
    cubes_.clear();
    slots = std::min(slots, kMaxPointShadows);
    size_ = slots && !lights.empty() ? size : 0u;
    map_cubes_ = size_ ? point_shadow_cubes(slots) : 0u;
    if (!keyed_ || keyed_lights_ != lights.size()) {
        by_key_ = LampShadowEntries(point_shadow_keys(lights));
        entries_.assign(lights.size(), kNoLampShadow);
        shadowed_.clear();
        keyed_lights_ = lights.size();
        keyed_ = true;
    }
    if (!size_) {
        for (const std::uint32_t light : shadowed_) entries_[light] = kNoLampShadow;
        shadowed_.clear();
        return;
    }
    shadows.sync(slots, lamp_map_number(size_, epoch));
    // As plan_point_shadows and draw_point_shadows: the new lights' cubes, then a cube whose cutouts changed.
    const std::vector<std::uint32_t> builds = shadows.update(lights, camera, dt, sky);
    std::vector<std::uint32_t> drawn = builds;
    if (const auto refresh = shadows.cutout_refresh(texture_ms, builds.size())) drawn.push_back(*refresh);
    for (const std::uint32_t slot : drawn) {
        const auto& s = shadows.slots()[slot];
        if (s.light < 0 || static_cast<std::size_t>(s.light) >= lights.size()) continue;
        const auto& l = lights[static_cast<std::size_t>(s.light)];
        cubes_.push_back({slot, l.position, l.radius});
    }
    // No live cubes yet (no casters drawn over a cache): every slot's lookups read its cache.
    for (std::uint32_t i = 0; i < shadows.slot_count(); ++i) shadows.set_live(i, false);
    shadows.apply(lighting, lights, camera, size_);
    by_key_.fill(lighting, entries_, shadowed_);
}

void LampShadowPlan::built(PointShadows& shadows, std::uint64_t texture_ms,
                           std::span<const std::vector<ShadowCutout>> cutouts) {
    for (std::size_t i = 0; i < cubes_.size(); ++i)
        shadows.mark_built(cubes_[i].slot, texture_ms,
                           i < cutouts.size() ? std::span<const ShadowCutout>(cutouts[i]) : std::span<const ShadowCutout>{});
    cubes_.clear();
}

} // namespace hailstone::render
