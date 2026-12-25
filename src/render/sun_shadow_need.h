#pragma once

#include <cstdint>
#include <optional>

#include "render/rhi.h"

// When the modern lighting needs the sun's shadow map: its seven layers are the four cascade layers, the cover map,
// the water map and the under layer, 224 MiB at 4096 texels and 16 bits. Inside a zone with no sun and no water
// nothing draws into them and nothing reads them (the shaders' lookups are off by shadow_params and cover_params).

namespace hailstone::render {

// `modern_lighting`: SceneOptions::modern_lighting; the classic lighting asks for no map at any size (lighting_budgets
// sets shadow_size 0). `zone_known`: the zone in play has its own time type and water (ClientApp::load_zone). Until a
// zone's type is known the map counts as needed; the client does not ask then (the login, a zone's load) and holds the
// map as it was. `outdoor`: OP_NewZone time types 1, 2 and 5, as render::daylight's `outdoor`.
// `water`: the zone has water surfaces, which draw the water layer (ZoneRenderer::has_water).
inline bool sun_shadow_map_needed(bool modern_lighting, bool zone_known, bool outdoor, bool water) {
    if (!modern_lighting) return false;
    return !zone_known || outdoor || water;
}

// A renderer module's rhi::Effects::let_go this frame, from `before` (the last frame's), as the Vulkan renderer lets
// its own go: the sun's atlas where sun_shadow_map_needed says no, the opaque colour copy where the modern lighting
// has no water to read it (VkContext::set_water_copy). `water`: the zone's (PortableZone::has_water), unknown keeping
// both. What is needed is kept at once; what is not is let go only while `covered` (the loading screen, or the zone
// settling behind it), since the module waits for the GPU then and the wait would show in play.
inline std::uint32_t module_let_go(std::uint32_t before, bool modern_lighting, bool outdoor, std::optional<bool> water,
                                   bool covered) {
    const bool sun = sun_shadow_map_needed(modern_lighting, water.has_value(), outdoor, water.value_or(true));
    const bool copy = modern_lighting && water.value_or(true);
    std::uint32_t let_go = before;
    const auto apply = [&](bool needed, std::uint32_t bit) {
        if (needed) let_go &= ~bit;
        else if (covered) let_go |= bit;
    };
    apply(sun, rhi::kLetGoSunAtlas);
    apply(copy, rhi::kLetGoWaterCopy);
    return let_go;
}

} // namespace hailstone::render
