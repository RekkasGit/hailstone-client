#pragma once

#include <array>
#include <span>

#include "render/gpu.h"
#include "render/vk_context.h"

namespace hailstone::render {

// The depth resolve keeps only sample zero. It cannot prove that a chunk is
// hidden at every sample, so the indirect path only uses single-sample depth.
inline bool zone_visibility_supported(const DeviceCaps& caps, VkSampleCountFlagBits samples, std::size_t count) {
    return caps.indirect_count && samples == VK_SAMPLE_COUNT_1_BIT && count && count <= 1u << 20;
}

struct VisibilityChunk {
    glm::vec4 lo, hi, origin;
    glm::uvec4 draw;
};
static_assert(sizeof(VisibilityChunk) == 64);

struct VisibilityCounts {
    std::uint32_t triangles, hidden, visible;
};

class ZoneVisibility {
public:
    explicit ZoneVisibility(VkContext& vk) : vk_(vk) {}
    ~ZoneVisibility();
    void create(std::span<const VisibilityChunk> chunks, const std::filesystem::path& shaders,
                std::span<const glm::uvec2> ranges = {});
    VisibilityCounts dispatch(const FrameInfo& frame, VkDescriptorImageInfo depth, const glm::mat4& vp,
                              glm::vec3 eye, float scale, unsigned flags);
    unsigned draw(const FrameInfo& frame, unsigned first, unsigned count) const;

private:
    VkContext& vk_;
    Buffer chunks_;
    unsigned count_ = 0;
    unsigned groups_ = 0;
    std::vector<unsigned> group_for_first_;
    struct Slot {
        Buffer tiles, commands, counts;
        VkDescriptorSet set{};
        void* mapped = nullptr;
        bool written = false;
    };
    std::array<Slot, VkContext::kFramesInFlight> slots_{};
    VkDescriptorSetLayout set_layout_{};
    VkDescriptorPool pool_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
};

} // namespace hailstone::render
