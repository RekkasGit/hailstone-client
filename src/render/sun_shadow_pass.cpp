#include "render/sun_shadow_pass.h"

#include "core/log.h"
#include "render/actor_renderer.h"
#include "render/cover_map.h"
#include "render/culling.h"
#include "render/object_renderer.h"
#include "render/scene_lighting.h"
#include "render/zone_renderer.h"

namespace hailstone::render {

std::uint32_t SunShadows::plan(VkContext& vk, const ShadowCamera& camera, const glm::vec3& to_light, float distance,
                               const ZoneRenderer& zone, const ActorRenderer* actors, const ObjectRenderer* objects,
                               const glm::vec4& wind, SceneLighting& lighting) {
    cache_.set_enabled(vk.scene_options().shadow_keep);
    const std::uint32_t size = vk.shadow_size();
    const auto moving = [&](const Frustum& view) {
        return (actors && actors->casts_in(view)) || zone.shadow_casters_move(view, wind);
    };
    const auto signature = [&](const Frustum& view) { return objects ? objects->shadow_signature(view) : 0; };
    // Before the first drawing everything counts as busy.
    std::array<ShadowCasters, kShadowCascades> casters;
    casters.fill({true, 0});
    if (cache_.enabled() && cache_.valid())
        for (std::uint32_t c = 0; c < kShadowCascades; ++c) {
            const Frustum view = frustum_from(cache_.kept_view(c));
            const std::uint64_t still = signature(view);
            const bool unsettled = objects_[c].step(still);
            casters[c] = {unsettled || moving(view), still};
        }
    ShadowCascades cascades = fit_shadow_cascades(camera, to_light, distance, kShadowCasterReach, size,
                                                  cache_.padding(), cache_.room(casters));
    const std::uint32_t draw = cache_.plan(
        cascades, to_light, size, cover_contents(zone.id(), vk.shadow_generation(), vk.abandoned_frames()), casters);
    if (cache_.enabled())
        for (std::uint32_t c = 0; c < kShadowCascades; ++c) {
            if (!(draw & (1u << c))) continue;
            const Frustum view = frustum_from(cache_.kept_view(c));
            const std::uint64_t still = signature(view);
            objects_[c].redrawn(still);
            cache_.note_drawn(c, {objects_[c].unsettled() || moving(view), still});
        }
    set_shadows(lighting, cascades, size, camera.position, camera.forward);
    vk.set_shadow_scissors(cascades.scissor);
    return draw;
}

void SunShadows::log_redraws() const {
    const ShadowRedrawCounts& counts = cache_.redraws();
    const auto of = [&](std::uint32_t c, ShadowRedraw why) { return counts.drawn[c][static_cast<std::size_t>(why)]; };
    for (std::uint32_t c = 0; c < kShadowCascades; ++c) {
        std::uint64_t drawn = 0;
        for (const std::uint64_t n : counts.drawn[c]) drawn += n;
        log::info("sun shadows: cascade {} drawn {} of {} frames (view {}, casters {}, sun {}, age {}, busy {}, "
                  "afresh {})",
                  c, drawn, counts.frames, of(c, ShadowRedraw::View), of(c, ShadowRedraw::Casters),
                  of(c, ShadowRedraw::Sun), of(c, ShadowRedraw::Age), of(c, ShadowRedraw::Busy),
                  of(c, ShadowRedraw::Reset));
    }
}

} // namespace hailstone::render
