#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>

#include "assets/texture.h"

namespace hailstone::render::zone_stream {

// A small chain stays bound even if a read fails or the camera teleports. Limit a promotion to
// a 4K block-compressed image, and keep unsupported or incomplete chains on the regular upload path.
inline constexpr unsigned kMaxDrop = 4;
inline constexpr unsigned kFadeSteps = 4; // per mip

inline unsigned coarse_level(const assets::Image& image) {
    using assets::PixelFormat;
    if (image.format != PixelFormat::BC7 && image.format != PixelFormat::BC5 && image.format != PixelFormat::BC4)
        return 0;
    auto side = std::max(image.width, image.height);
    unsigned drop = 0;
    while (side > 256 && drop < kMaxDrop) {
        side >>= 1;
        ++drop;
    }
    return side <= 256 && image.mips.size() > drop + 1 ? drop : 0;
}

inline void keep_tail(assets::Image& image, unsigned drop) {
    image.width = std::max(1u, image.width >> drop);
    image.height = std::max(1u, image.height >> drop);
    image.mips.erase(image.mips.begin(), image.mips.begin() + drop);
}

// Extra detail only. The permanent tails already count in heap usage. Leave 10% for other
// renderers and transient uploads and never spend more than an eighth of the local budget.
inline std::uint64_t detail_budget(std::uint64_t budget, std::uint64_t usage, std::uint64_t resident) {
    const auto other = usage - std::min(usage, resident);
    const auto ceiling = budget - budget / 10;
    return other >= ceiling ? 0 : std::min(budget / 8, ceiling - other);
}

struct Demand {
    std::uint64_t bytes = 0;
    float distance = std::numeric_limits<float>::max();
    bool resident = false;
    bool wanted = false;
    bool failed = false;

    // A wider exit band keeps the camera from cycling the same texture at a boundary.
    float priority() const { return resident ? distance * 0.8f : distance; }
};

// The caller reuses the sorted indices for the read queue. Slot order breaks ties between maps
// of one material (colour first). A large image that does not fit need not block smaller ones.
inline void select(std::span<Demand> demand, std::span<std::size_t> order, std::uint64_t budget, float range) {
    std::sort(order.begin(), order.end(), [&](auto a, auto b) {
        const float x = demand[a].priority(), y = demand[b].priority();
        return x == y ? a < b : x < y;
    });
    for (auto i : order) {
        auto& item = demand[i];
        item.wanted = !item.failed && item.priority() <= range && item.bytes <= budget;
        if (item.wanted) budget -= item.bytes;
    }
}

} // namespace hailstone::render::zone_stream
