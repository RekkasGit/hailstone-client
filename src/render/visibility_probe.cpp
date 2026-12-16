#include "render/visibility_probe.h"

#include <array>
#include <cstring>
#include <stdexcept>

#include "render/gpu.h"
#include "render/pipeline_objects.h"
#include "render/vk_context.h"

namespace hailstone::render {
namespace {

struct Experiment {
    VkContext& vk;
    std::array<Buffer, 7> storage{};
    std::size_t next = 0;
    VkAccelerationStructureKHR bottom{}, top{};
    VkDescriptorSetLayout set_layout{};
    VkDescriptorPool pool{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};

    ~Experiment() {
        vk.retire([d = vk.device(), a = vk.allocator(), storage = storage, top = top, bottom = bottom,
                   pipeline = pipeline, layout = layout, pool = pool, set_layout = set_layout]() mutable {
            vkDestroyPipeline(d, pipeline, nullptr);
            vkDestroyPipelineLayout(d, layout, nullptr);
            vkDestroyDescriptorPool(d, pool, nullptr);
            vkDestroyDescriptorSetLayout(d, set_layout, nullptr);
            vkDestroyAccelerationStructureKHR(d, top, nullptr);
            vkDestroyAccelerationStructureKHR(d, bottom, nullptr);
            for (auto& b : storage) b.destroy(a);
        });
    }

    Buffer& buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, const void* source = nullptr) {
        Buffer& b = storage.at(next++);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = bytes;
        info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO;
        if (source) alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        VmaAllocationInfo memory{};
        vk_check(vmaCreateBuffer(vk.allocator(), &info, &alloc, &b.buffer, &b.allocation, &memory), "probe buffer");
        if (source) {
            std::memcpy(memory.pMappedData, source, bytes);
            vk_check(vmaFlushAllocation(vk.allocator(), b.allocation, 0, bytes), "probe upload");
        }
        return b;
    }

    VkDeviceAddress address(const Buffer& b) {
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = b.buffer;
        return vkGetBufferDeviceAddress(vk.device(), &info);
    }

    void build(VkAccelerationStructureKHR& result, VkAccelerationStructureGeometryKHR& geometry, unsigned primitives) {
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = geometry.geometryType == VK_GEOMETRY_TYPE_TRIANGLES_KHR ?
                    VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
        info.geometryCount = 1;
        info.pGeometries = &geometry;
        VkAccelerationStructureBuildSizesInfoKHR size{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(vk.device(), VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                &info, &primitives, &size);
        VkAccelerationStructureCreateInfoKHR create{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        create.type = info.type;
        create.size = size.accelerationStructureSize;
        create.buffer = buffer(create.size, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR).buffer;
        check_created(vkCreateAccelerationStructureKHR(vk.device(), &create, nullptr, &result), result, "probe AS");
        info.dstAccelerationStructure = result;
        VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &limits;
        vkGetPhysicalDeviceProperties2(vk.physical_device(), &properties);
        const VkDeviceSize mask = limits.minAccelerationStructureScratchOffsetAlignment - 1;
        auto& scratch = buffer(size.buildScratchSize + mask, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        info.scratchData.deviceAddress = (address(scratch) + mask) & ~mask;
        VkAccelerationStructureBuildRangeInfoKHR range{primitives, 0, 0, 0};
        const auto* ranges = &range;
        vk.immediate_submit([&](VkCommandBuffer cmd) {
            vkCmdBuildAccelerationStructuresKHR(cmd, 1, &info, &ranges);
            VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            ready.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
            ready.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                                 VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR |
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &ready, 0, nullptr, 0, nullptr);
        });
    }

    void ceiling() {
        constexpr float plane[]{-24,-24,0, 24,-24,0, 24,24,0, -24,-24,0, 24,24,0, -24,24,0};
        constexpr auto input = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        VkAccelerationStructureGeometryKHR mesh{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        mesh.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        auto& triangles = mesh.geometry.triangles;
        triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
        triangles.vertexData.deviceAddress = address(buffer(sizeof(plane), input, plane));
        triangles.vertexStride = 12;
        triangles.maxVertex = 5;
        triangles.indexType = VK_INDEX_TYPE_NONE_KHR;
        build(bottom, mesh, 2);
        VkAccelerationStructureDeviceAddressInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        info.accelerationStructure = bottom;
        VkAccelerationStructureInstanceKHR instance{};
        for (int i = 0; i < 3; ++i) instance.transform.matrix[i][i] = 1.0f;
        instance.mask = 255;
        instance.accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(vk.device(), &info);
        VkAccelerationStructureGeometryKHR scene{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        scene.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
        scene.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
        scene.geometry.instances.data.deviceAddress = address(buffer(sizeof(instance), input, &instance));
        build(top, scene, 1);
    }
};

} // namespace

void probe_visibility(VkContext& vk, const std::filesystem::path& shaders, std::span<VisibilitySample> samples) {
    if (!vkCreateAccelerationStructureKHR || samples.size() < 2 || samples.size() > 65536)
        throw std::invalid_argument("Visibility probe needs ray queries and a bounded grid");
    Experiment test{vk};
    test.ceiling();
    auto& data = test.buffer(samples.size_bytes(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, samples.data());
    constexpr auto compute = VK_SHADER_STAGE_COMPUTE_BIT;
    constexpr auto accel = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    constexpr auto storage = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    const auto d = vk.device();
    VkDescriptorSetLayoutBinding bindings[]{{0, accel, 1, compute, nullptr}, {1, storage, 1, compute, nullptr}};
    VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    si.bindingCount = 2;
    si.pBindings = bindings;
    check_created(vkCreateDescriptorSetLayout(d, &si, nullptr, &test.set_layout), test.set_layout, "probe set");
    VkDescriptorPoolSize sizes[]{{accel, 1}, {storage, 1}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = sizes;
    check_created(vkCreateDescriptorPool(d, &pi, nullptr, &test.pool), test.pool, "probe pool");
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = test.pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &test.set_layout;
    VkDescriptorSet set{};
    vk_check(vkAllocateDescriptorSets(d, &ai, &set), "probe descriptors");
    VkWriteDescriptorSetAccelerationStructureKHR as{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
    as.accelerationStructureCount = 1;
    as.pAccelerationStructures = &test.top;
    VkDescriptorBufferInfo result{data.buffer, 0, samples.size_bytes()};
    VkWriteDescriptorSet writes[]{{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, &as, set, 0, 0, 1, accel},
                                  {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1, storage, nullptr, &result}};
    vkUpdateDescriptorSets(d, 2, writes, 0, nullptr);
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    const VkPushConstantRange range{compute, 0, 8};
    li.pPushConstantRanges = &range;
    li.pushConstantRangeCount = 1;
    li.setLayoutCount = 1;
    li.pSetLayouts = &test.set_layout;
    check_created(vkCreatePipelineLayout(d, &li, nullptr, &test.layout), test.layout, "probe layout");
    PipelineShader shader(d, shaders / "visibility_probe.comp.spv");
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, compute, shader, "main", nullptr};
    ci.layout = test.layout;
    check_created(make_pipeline(d, vk.pipeline_cache(), ci, &test.pipeline, "visibility probe"), test.pipeline, "probe pipeline");
    vk.immediate_submit([&](VkCommandBuffer cmd) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, test.pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, test.layout, 0, 1, &set, 0, nullptr);
        const auto count = static_cast<unsigned>(samples.size() - 2);
        for (unsigned frame = 0; frame < 2; ++frame) {
            const unsigned step[]{count, frame};
            vkCmdPushConstants(cmd, test.layout, compute, 0, sizeof(step), step);
            vkCmdDispatch(cmd, 2 + (count + 63) / 64, 1, 1);
            VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            ready.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                                 0, 1, &ready, 0, nullptr, 0, nullptr);
        }
    });
    vk_check(vmaInvalidateAllocation(vk.allocator(), data.allocation, 0, VK_WHOLE_SIZE), "probe readback");
    VmaAllocationInfo memory{};
    vmaGetAllocationInfo(vk.allocator(), data.allocation, &memory);
    std::memcpy(samples.data(), memory.pMappedData, samples.size_bytes());
}
} // namespace hailstone::render
