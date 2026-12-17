#pragma once

// The zone's light in a pass of its own (docs/graphics.md "The zone's light pass"): over the depth pre-pass, before
// the zone's colour pass, the zone's lamps, the dynamic lights and the rest of its light but the sun's direct light are
// worked out into a float target (VkContext::zone_light_pass) at a coarser fragment shading rate (the pipeline's own,
// VK_KHR_fragment_shading_rate); the colour pass reads them at its pixel and adds the sun's direct light, its shadow
// and the textures at full rate. Kept apart from Vulkan so the setting's words are tested.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace hailstone::render {

// The rate the zone's light is worked out at. Off: in the colour pass, as without the pass. Full: in its own pass at
// every pixel (the split alone, for comparing pictures). Wide: once for each 2 x 1 pixels; Quad: for each 2 x 2.
enum class ZoneLightRate : std::uint8_t { Off, Full, Wide, Quad };

// A fragment's size in pixels at a rate (VkPipelineFragmentShadingRateStateCreateInfoKHR::fragmentSize).
struct FragmentSize {
    std::uint32_t width = 1;
    std::uint32_t height = 1;
};

inline constexpr FragmentSize zone_light_fragment_size(ZoneLightRate rate) {
    constexpr std::uint32_t kCoarse = 2; // a coarse fragment's side: 2 x 1 and 2 x 2 every device with the rate has
    switch (rate) {
    case ZoneLightRate::Wide: return {kCoarse, 1};
    case ZoneLightRate::Quad: return {kCoarse, kCoarse};
    case ZoneLightRate::Off:
    case ZoneLightRate::Full: break;
    }
    return {};
}

// The setting's words (the viewer's --zone-light; display.zone_light): off, 1x1, 2x1 and 2x2, in ZoneLightRate's
// order.
inline constexpr std::array<std::string_view, 4> kZoneLightRateNames{"off", "1x1", "2x1", "2x2"};

inline std::string_view zone_light_rate_name(ZoneLightRate rate) {
    return kZoneLightRateNames[static_cast<std::size_t>(rate)];
}

// The rate a word names; nullopt for any other word (case matters, as for the other display words).
inline std::optional<ZoneLightRate> parse_zone_light_rate(std::string_view text) {
    for (std::size_t i = 0; i < kZoneLightRateNames.size(); ++i)
        if (text == kZoneLightRateNames[i]) return static_cast<ZoneLightRate>(i);
    return std::nullopt;
}

} // namespace hailstone::render
