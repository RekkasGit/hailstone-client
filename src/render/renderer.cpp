#include "render/renderer.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "assets/texture.h"
#include "render/device_status.h"
#include "render/texture_prepare.h"

namespace hailstone::render {
namespace {

std::size_t image_bytes(std::uint32_t w, std::uint32_t h) {
    if (!w || !h || std::numeric_limits<std::size_t>::max() / 4 / w < h)
        throw std::invalid_argument("Invalid renderer image extent");
    return static_cast<std::size_t>(w) * h * 4;
}

[[noreturn]] void fail(const char* stage, const rhi::Error& error) {
    const std::string reason(error.text, std::find(std::begin(error.text), std::end(error.text), '\0'));
    const auto message = std::string(stage) + ": " + reason;
    if (error.status == rhi::Status::DeviceLost) throw DeviceLost(message);
    throw std::runtime_error(message);
}

bool vertex_kind(rhi::BufferKind kind) {
    return kind == rhi::BufferKind::Vertex || kind == rhi::BufferKind::FrameVertex;
}

struct Resource {
    std::vector<std::byte> data; // empty for a FrameVertex buffer
    std::uint64_t bytes = 0;     // a buffer's
    std::uint32_t width = 0, height = 0; // A nonzero width denotes a texture.
    rhi::BufferKind kind = rhi::BufferKind::Vertex;
    std::uint64_t native = 0;
    bool material = false;
    std::uint32_t lowest = 0, highest = 0;
    assets::Image image; // Renderer::image's, its levels in place of `data`
};

bool block_format(assets::PixelFormat format) { return format != assets::PixelFormat::RGBA8; }

} // namespace

struct Renderer::State {
    rhi::Backend backend;
    rhi::DeviceOptions options;
    std::unique_ptr<rhi::Device, void (*)(rhi::Device*)> device;
    std::uint64_t next = 1;
    bool defer_recovery = false;
    std::string loss;
    std::uint64_t shadow_epoch = 0; // Renderer::shadow_epoch
    std::unordered_map<std::uint64_t, Resource> resources;
    std::vector<rhi::Draw> commands;

    State(const rhi::Backend& b, const rhi::DeviceOptions& opts)
        : backend(b), options(opts), device(nullptr, backend.destroy) {
        create();
    }

    static void upload_image(rhi::Device& target, Resource& r, rhi::Error& error) {
        const assets::Image* image = &r.image;
        const bool blocks = block_format(image->format);
        assets::Image decoded;
        // D3D12 takes a block format only when level zero is whole blocks; anything else is decoded first.
        if (blocks && (!target.image || r.width % 4 || r.height % 4)) {
            decoded = assets::to_rgba8(*image);
            image = &decoded;
        }
        std::array<const std::uint8_t*, 32> levels{};
        for (std::size_t i = 0; i < image->mips.size(); ++i)
            levels[i] = reinterpret_cast<const std::uint8_t*>(image->mips[i].data());
        const auto count = static_cast<std::uint32_t>(image->mips.size());
        if (target.image)
            r.native = target.image(target.self, static_cast<rhi::TextureFormat>(image->format), r.width, r.height,
                                    levels.data(), count, error).id;
        else if (count > 1 && target.mipped_texture)
            r.native = target.mipped_texture(target.self, r.width, r.height, levels.data(), count, error).id;
        else
            r.native = target.texture(target.self, r.width, r.height, levels[0], error).id;
    }

    static void upload(rhi::Device& target, Resource& r, rhi::Error& error) {
        if (!r.image.mips.empty()) {
            upload_image(target, r, error);
        } else if (r.material && target.mipped_texture && (r.width > 1 || r.height > 1)) {
            // Use the same linear-light filter and cutout coverage as full Vulkan.
            // Retain only level zero for a device restart.
            assets::Image image;
            image.width = r.width;
            image.height = r.height;
            image.mips.emplace_back(r.data);
            assets::build_color_mips(image);
            std::array<const std::uint8_t*, 32> levels{};
            for (std::size_t i = 0; i < image.mips.size(); ++i)
                levels[i] = reinterpret_cast<const std::uint8_t*>(image.mips[i].data());
            r.native = target.mipped_texture(target.self, r.width, r.height, levels.data(),
                                             static_cast<std::uint32_t>(image.mips.size()), error).id;
        } else if (r.width) {
            const auto* pixels = reinterpret_cast<const std::uint8_t*>(r.data.data());
            r.native = target.texture(target.self, r.width, r.height, pixels, error).id;
        } else if (r.data.empty()) {
            // A frame's vertices, not kept: zeros draw nothing until the next frame replaces them.
            const std::vector<std::byte> zeros(static_cast<std::size_t>(r.bytes));
            r.native = target.buffer(target.self, r.kind, zeros.data(), r.bytes, error).id;
        } else {
            r.native = target.buffer(target.self, r.kind, r.data.data(), r.data.size(), error).id;
        }
    }

    // As add, but uploading `bytes` without keeping them (a frame's vertices).
    std::uint64_t add_unkept(Resource r, std::span<const std::byte> bytes) {
        if (!device && loss.empty()) throw DeviceLost("Renderer device is unavailable");
        auto it = resources.emplace(next++, std::move(r)).first;
        if (!loss.empty()) return it->first;
        rhi::Error error{};
        it->second.native = device->buffer(device->self, it->second.kind, bytes.data(), bytes.size(), error).id;
        if (!it->second.native) {
            // As add: a lost device keeps the handle (replayed as zeros) for the client's recovery.
            if (error.status == rhi::Status::DeviceLost && defer_recovery) {
                loss = "Device lost uploading renderer frame buffer";
                return it->first;
            }
            resources.erase(it);
            fail("Uploading renderer frame buffer", error);
        }
        return it->first;
    }

    void create() {
        // Release the old swapchain before creating another for the same window. Publish the
        // new device only after every live handle has been restored, including a failed upload.
        ++shadow_epoch; // a new device keeps nothing an earlier frame drew
        device.reset();
        rhi::Error error{};
        decltype(device) replacement(backend.create(options, error), backend.destroy);
        if (!replacement) fail("Creating renderer", error);
        if (!replacement->buffer || !replacement->texture || !replacement->release_buffer ||
            !replacement->release_texture || !replacement->submit)
            throw std::runtime_error("Incomplete renderer device");
        for (auto& [id, r] : resources) {
            (void)id;
            rhi::Error replay{};
            upload(*replacement, r, replay);
            if (!r.native) fail("Restoring renderer resource", replay);
        }
        device = std::move(replacement);
        loss.clear();
    }

    std::uint64_t add(Resource r) {
        if (!device && loss.empty()) throw DeviceLost("Renderer device is unavailable");
        auto it = resources.emplace(next++, std::move(r)).first;
        // Keep building the logical scene after a loss. The next restart
        // uploads all live handles, including the rest of this zone load.
        if (!loss.empty()) return it->first;
        try {
            rhi::Error error{};
            upload(*device, it->second, error);
            if (!it->second.native) {
                if (error.status != rhi::Status::DeviceLost) fail("Uploading renderer resource", error);
                if (defer_recovery) {
                    loss = "Device lost uploading renderer resource";
                    return it->first;
                }
                // A standalone tool replays once, never during recovery.
                create();
            }
        } catch (...) {
            resources.erase(it);
            throw;
        }
        return it->first;
    }

    void release(std::uint64_t id, bool texture) {
        if (!id) return;
        const auto it = resources.find(id);
        if (it == resources.end() || (it->second.width != 0) != texture) return;
        if (device && loss.empty()) {
            if (texture) device->release_texture(device->self, {it->second.native});
            else device->release_buffer(device->self, {it->second.native});
        }
        resources.erase(it);
    }

    // The flora's pictures, as the device names them (as record does a draw's texture).
    rhi::Flora flora_commands{};
    const rhi::Flora* record(const rhi::Flora* flora) {
        if (!flora || !flora->draw_count) return nullptr;
        flora_commands = *flora;
        for (std::uint32_t i = 0; i < flora->texture_count; ++i) {
            const auto it = resources.find(flora->textures[i].id);
            if (it == resources.end() || !it->second.width) throw std::invalid_argument("Invalid flora texture");
            flora_commands.textures[i].id = it->second.native;
        }
        return &flora_commands;
    }

    // The characters' parts and textures, as the device names them, after the checks present made.
    rhi::Actors actor_commands{};
    std::vector<rhi::ActorPart> actor_parts;
    std::vector<rhi::Texture> actor_textures;
    const rhi::Actors* record(const rhi::Actors* actors) {
        if (!actors || !actors->part_count) return nullptr;
        actor_commands = *actors;
        actor_parts.assign(actors->parts, actors->parts + actors->part_count);
        for (auto& part : actor_parts) {
            part.vertices.id = resources.at(part.vertices.id).native;
            part.indices.id = resources.at(part.indices.id).native;
        }
        actor_textures.assign(actors->textures, actors->textures + actors->texture_count);
        for (auto& texture : actor_textures) texture.id = resources.at(texture.id).native;
        for (auto& buffer : actor_commands.grid)
            if (buffer.id) buffer.id = resources.at(buffer.id).native;
        actor_commands.parts = actor_parts.data();
        actor_commands.textures = actor_textures.data();
        return &actor_commands;
    }

    // Whether `actors` is a frame's characters the device can draw: its buffers and textures live and of their kinds,
    // its parts' index ranges and vertices in their buffers, its records and ranges within their counts.
    bool valid(const rhi::Actors& a, std::size_t draws, const rhi::Effects* effects) const {
        using A = rhi::Actors;
        const auto buffer = [&](rhi::Buffer b, rhi::BufferKind kind) -> const Resource* {
            const auto it = resources.find(b.id);
            return it != resources.end() && !it->second.width && it->second.kind == kind ? &it->second : nullptr;
        };
        const auto range = [&](const rhi::ActorRange& r) { return std::uint64_t{r.first} + r.count <= a.part_count; };
        if (!a.parts || !a.bones || !a.bone_bytes || a.bone_bytes % A::kBoneBytes ||
            a.bone_bytes > std::uint64_t{A::kBoneBytes} * A::kMaxBones || !a.lighting || !a.lighting_bytes ||
            a.lighting_bytes % 16 || (a.lamps && (!a.lamp_bytes || a.lamp_bytes % 4)) || !a.views ||
            !a.view_count || a.view_count > A::kMaxViews || !a.textures || !a.texture_count ||
            a.texture_count > A::kMaxTextures || a.opaque_at > draws || a.translucent_at > draws ||
            a.opaque_at > a.translucent_at || !range(a.opaque) || !range(a.translucent) || !range(a.mirror) ||
            a.cascade_count > A::kMaxCascades || (a.mirror.count && !effects) ||
            (a.cascade_count && (!effects || !effects->shadow_size)))
            return false;
        if (a.grid[0].id) {
            for (const auto& g : a.grid)
                if (!buffer(g, rhi::BufferKind::Raw)) return false;
            if (!a.lamp_shadows || !a.lamp_shadow_bytes || a.lamp_shadow_bytes % 4 || !a.lamp_constants ||
                !a.lamp_constant_bytes || a.lamp_constant_bytes % 16)
                return false;
        } else if (a.grid[1].id || a.grid[2].id) {
            return false;
        }
        for (std::uint32_t i = 0; i < a.cascade_count; ++i) {
            const auto& c = a.cascades[i];
            if (!range(c.parts) || std::uint64_t{c.x} + c.width > effects->shadow_size ||
                std::uint64_t{c.y} + c.height > effects->shadow_size)
                return false;
        }
        for (std::uint32_t i = 0; i < a.texture_count; ++i) {
            const auto it = resources.find(a.textures[i].id);
            if (it == resources.end() || !it->second.width) return false;
        }
        for (std::uint32_t i = 0; i < a.part_count; ++i) {
            const auto& part = a.parts[i];
            const auto* v = buffer(part.vertices, rhi::BufferKind::Raw);
            const auto* x = buffer(part.indices, rhi::BufferKind::Index);
            if (!v || !x || part.view >= a.view_count || part.pass > 2 || part.two_sided > 1 || part.front_ccw > 1 ||
                v->bytes % A::kVertexBytes ||
                std::uint64_t{part.first_index} + part.index_count > x->data.size() / sizeof(std::uint32_t))
                return false;
            // As a draw's: the whole buffer's bounds prove most parts, a part's own indices the rest.
            const auto count = v->bytes / A::kVertexBytes;
            if (x->highest >= count) {
                for (std::size_t j = 0; j < part.index_count; ++j) {
                    std::uint32_t index;
                    std::memcpy(&index, x->data.data() + (part.first_index + j) * sizeof(index), sizeof(index));
                    if (index >= count) return false;
                }
            }
        }
        return true;
    }

    // The zone's buffers and textures, as the device names them, after the checks present made.
    rhi::Zone zone_commands{};
    std::vector<rhi::Texture> zone_textures;
    const rhi::Zone* record(const rhi::Zone* zone) {
        if (!zone || !zone->run_count) return nullptr;
        zone_commands = *zone;
        for (auto* b : {&zone_commands.vertices, &zone_commands.instances, &zone_commands.indices})
            b->id = resources.at(b->id).native;
        for (auto& buffer : zone_commands.grid)
            if (buffer.id) buffer.id = resources.at(buffer.id).native;
        zone_textures.assign(zone->textures, zone->textures + zone->texture_count);
        for (auto& texture : zone_textures) texture.id = resources.at(texture.id).native;
        zone_commands.textures = zone_textures.data();
        return &zone_commands;
    }

    // Whether `z` is a frame's zone the device can draw: its buffers and textures live and of their kinds, its runs'
    // indices, vertices and instances in their buffers, its blocks and ranges within their limits.
    bool valid(const rhi::Zone& z, std::size_t draws, const rhi::Effects* effects) const {
        using Z = rhi::Zone;
        const auto buffer = [&](rhi::Buffer b, rhi::BufferKind kind) -> const Resource* {
            const auto it = resources.find(b.id);
            return it != resources.end() && !it->second.width && it->second.kind == kind ? &it->second : nullptr;
        };
        const auto range = [&](const rhi::ZoneRange& r) { return std::uint64_t{r.first} + r.count <= z.run_count; };
        const auto* v = buffer(z.vertices, rhi::BufferKind::Raw);
        const auto* n = buffer(z.instances, rhi::BufferKind::Raw);
        const auto* x = buffer(z.indices, rhi::BufferKind::Index);
        if (!v || !n || !x || !v->bytes || v->bytes % Z::kVertexBytes || !n->bytes || n->bytes % Z::kInstanceBytes ||
            !z.runs || !z.scene || !z.scene_bytes || z.scene_bytes % 16 || z.scene_bytes > Z::kMaxSceneBytes ||
            (z.motions && (!z.motion_bytes || z.motion_bytes % 16)) || !z.textures || !z.texture_count ||
            z.texture_count > Z::kMaxTextures || z.opaque_at > draws || z.translucent_at > draws ||
            z.opaque_at > z.translucent_at || !range(z.opaque) || !range(z.translucent) || !range(z.mirror) ||
            z.water_copies > 1 || z.cascade_count > Z::kMaxCascades || (z.mirror.count && !effects) ||
            z.mirror_slot >= z.texture_count || (z.cascade_count && (!effects || !effects->shadow_size)) ||
            (z.cascade_count && (!z.caster_scene || !z.caster_scene_bytes || z.caster_scene_bytes % 16 ||
                                 z.caster_scene_bytes > Z::kMaxSceneBytes)))
            return false;
        if (z.grid[0].id) {
            for (const auto& g : z.grid)
                if (!buffer(g, rhi::BufferKind::Raw)) return false;
            if (!z.lamp_shadows || !z.lamp_shadow_bytes || z.lamp_shadow_bytes % 4 || !z.lamp_constants ||
                !z.lamp_constant_bytes || z.lamp_constant_bytes % 16)
                return false;
        } else if (z.grid[1].id || z.grid[2].id) {
            return false;
        }
        for (std::uint32_t i = 0; i < z.cascade_count; ++i) {
            const auto& c = z.cascades[i];
            if (!range(c.runs) || std::uint64_t{c.x} + c.width > effects->shadow_size ||
                std::uint64_t{c.y} + c.height > effects->shadow_size)
                return false;
        }
        for (std::uint32_t i = 0; i < z.texture_count; ++i) {
            const auto it = resources.find(z.textures[i].id);
            if (it == resources.end() || !it->second.width) return false;
        }
        const auto vertices = v->bytes / Z::kVertexBytes, instances = n->bytes / Z::kInstanceBytes;
        const auto indices = x->data.size() / sizeof(std::uint32_t);
        for (std::uint32_t i = 0; i < z.run_count; ++i) {
            const auto& r = z.runs[i];
            if (r.pass > 2 || r.two_sided > 1 || r.front_ccw > 1 || !r.instance_count ||
                std::uint64_t{r.first_index} + r.index_count > indices ||
                std::uint64_t{r.first_instance} + r.instance_count > instances)
                return false;
            // As a draw's: the whole buffer's bounds prove most runs, a run's own indices the rest.
            if (x->highest >= vertices) {
                for (std::size_t j = 0; j < r.index_count; ++j) {
                    std::uint32_t index;
                    std::memcpy(&index, x->data.data() + (r.first_index + j) * sizeof(index), sizeof(index));
                    if (index >= vertices) return false;
                }
            }
        }
        return true;
    }

    // The objects' parts, buffers and textures, as the device names them, after the checks present made.
    rhi::Objects object_commands{};
    std::vector<rhi::ObjectPart> object_parts;
    std::vector<rhi::Texture> object_textures;
    const rhi::Objects* record(const rhi::Objects* objects) {
        if (!objects || !objects->part_count) return nullptr;
        object_commands = *objects;
        object_parts.assign(objects->parts, objects->parts + objects->part_count);
        for (auto& part : object_parts) {
            part.vertices.id = resources.at(part.vertices.id).native;
            part.indices.id = resources.at(part.indices.id).native;
        }
        object_textures.assign(objects->textures, objects->textures + objects->texture_count);
        for (auto& texture : object_textures) texture.id = resources.at(texture.id).native;
        for (auto& buffer : object_commands.grid)
            if (buffer.id) buffer.id = resources.at(buffer.id).native;
        object_commands.parts = object_parts.data();
        object_commands.textures = object_textures.data();
        return &object_commands;
    }

    // Whether `o` is a frame's objects the device can draw: its buffers and textures live and of their kinds, its
    // parts' indices and vertices in their buffers, the matrices and texture slots their push blocks name within the
    // frame's, its blocks and ranges within their limits.
    bool valid(const rhi::Objects& o, std::size_t draws, const rhi::Effects* effects) const {
        using O = rhi::Objects;
        const auto buffer = [&](rhi::Buffer b, rhi::BufferKind kind) -> const Resource* {
            const auto it = resources.find(b.id);
            return it != resources.end() && !it->second.width && it->second.kind == kind ? &it->second : nullptr;
        };
        const auto range = [&](const rhi::ObjectRange& r) { return std::uint64_t{r.first} + r.count <= o.part_count; };
        if (!o.parts || !o.matrices || !o.matrix_bytes || o.matrix_bytes % O::kMatrixBytes ||
            o.matrix_bytes > std::uint64_t{O::kMatrixBytes} * O::kMaxInstances || !o.lighting || !o.lighting_bytes ||
            o.lighting_bytes % 16 || !o.textures || !o.texture_count || o.texture_count > O::kMaxTextures ||
            o.opaque_at > draws || o.translucent_at > draws || o.opaque_at > o.translucent_at || !range(o.opaque) ||
            !range(o.translucent) || !range(o.mirror) || o.cascade_count > O::kMaxCascades ||
            (o.mirror.count && !effects) ||
            (o.cascade_count && (!effects || !effects->shadow_size)))
            return false;
        if (o.grid[0].id) {
            for (const auto& g : o.grid)
                if (!buffer(g, rhi::BufferKind::Raw)) return false;
            if (!o.lamp_shadows || !o.lamp_shadow_bytes || o.lamp_shadow_bytes % 4 || !o.lamp_constants ||
                !o.lamp_constant_bytes || o.lamp_constant_bytes % 16)
                return false;
        } else if (o.grid[1].id || o.grid[2].id) {
            return false;
        }
        for (std::uint32_t i = 0; i < o.cascade_count; ++i) {
            const auto& c = o.cascades[i];
            if (!range(c.parts) || std::uint64_t{c.x} + c.width > effects->shadow_size ||
                std::uint64_t{c.y} + c.height > effects->shadow_size)
                return false;
        }
        for (std::uint32_t i = 0; i < o.texture_count; ++i) {
            const auto it = resources.find(o.textures[i].id);
            if (it == resources.end() || !it->second.width) return false;
        }
        const auto matrices = o.matrix_bytes / O::kMatrixBytes;
        const auto slot = [&](std::uint32_t word) {
            return (word & 0xffffu) < o.texture_count && (word >> 16) < o.texture_count;
        };
        for (std::uint32_t i = 0; i < o.part_count; ++i) {
            const auto& part = o.parts[i];
            const auto* v = buffer(part.vertices, rhi::BufferKind::Raw);
            const auto* x = buffer(part.indices, rhi::BufferKind::Index);
            if (!v || !x || !v->bytes || v->bytes % O::kVertexBytes || part.pass > 2 || part.two_sided > 1 ||
                part.front_ccw > 1 || part.push[O::kPushInstance] >= matrices || !slot(part.push[O::kPushTexture]) ||
                !slot(part.push[O::kPushMaps]) ||
                std::uint64_t{part.first_index} + part.index_count > x->data.size() / sizeof(std::uint32_t))
                return false;
            // As a draw's: the whole buffer's bounds prove most parts, a part's own indices the rest.
            const auto count = v->bytes / O::kVertexBytes;
            if (x->highest >= count) {
                for (std::size_t j = 0; j < part.index_count; ++j) {
                    std::uint32_t index;
                    std::memcpy(&index, x->data.data() + (part.first_index + j) * sizeof(index), sizeof(index));
                    if (index >= count) return false;
                }
            }
        }
        return true;
    }

    void record(std::span<const rhi::Draw> draws) {
        commands.assign(draws.begin(), draws.end());
        for (auto& d : commands) {
            const auto& v = resources.at(d.vertices.id);
            const auto& i = resources.at(d.indices.id);
            const auto& t = resources.at(d.texture.id);
            if (v.width || i.width || !t.width || !vertex_kind(v.kind) || vertex_kind(i.kind) ||
                d.blend > rhi::Blend::Overlay ||
                std::uint64_t(d.first_index) + d.index_count > i.data.size() / sizeof(std::uint32_t))
                throw std::invalid_argument("Invalid renderer draw");
            // Bounds for an entire mesh normally prove every sub-draw. For a sub-mesh
            // with a signed base vertex, check only its own range if needed.
            const auto fits = [&](std::uint32_t index) {
                const auto actual = std::int64_t(index) + d.vertex_offset;
                return actual >= 0 && static_cast<std::uint64_t>(actual) < v.bytes / sizeof(rhi::Vertex);
            };
            if (!fits(i.lowest) || !fits(i.highest)) {
                for (std::size_t j = 0; j < d.index_count; ++j) {
                    std::uint32_t index;
                    std::memcpy(&index, i.data.data() + (d.first_index + j) * sizeof(index), sizeof(index));
                    if (!fits(index)) throw std::invalid_argument("Renderer vertex index out of bounds");
                }
            }
            d.vertices.id = v.native;
            d.indices.id = i.native;
            d.texture.id = t.native;
        }
    }
};

Renderer::Renderer(const rhi::Backend& backend, const rhi::DeviceOptions& options)
    : state_(std::make_unique<State>(backend, options)) {}
Renderer::~Renderer() = default;
std::string_view Renderer::name() const { return state_->backend.name; }
bool Renderer::draws_actors() const { return (state_->backend.features & rhi::kDrawsActors) != 0; }
bool Renderer::draws_zone() const { return (state_->backend.features & rhi::kDrawsZone) != 0; }
bool Renderer::draws_objects() const { return (state_->backend.features & rhi::kDrawsObjects) != 0; }
bool Renderer::keeps_shadows() const { return (state_->backend.features & rhi::kKeepsShadows) != 0; }
std::uint64_t Renderer::shadow_epoch() const { return state_->shadow_epoch; }

rhi::Buffer Renderer::buffer(rhi::BufferKind kind, std::span<const std::byte> bytes) {
    if (bytes.empty()) throw std::invalid_argument("Empty renderer buffer");
    Resource r;
    r.kind = kind;
    r.bytes = bytes.size();
    r.data.assign(bytes.begin(), bytes.end());
    return {state_->add(std::move(r))};
}
rhi::Buffer Renderer::vertices(std::span<const rhi::Vertex> data) {
    return buffer(rhi::BufferKind::Vertex, std::as_bytes(data));
}
rhi::Buffer Renderer::indices(std::span<const std::uint32_t> data) {
    const auto handle = buffer(rhi::BufferKind::Index, std::as_bytes(data));
    auto& resource = state_->resources.at(handle.id);
    const auto bounds = std::minmax_element(data.begin(), data.end());
    resource.lowest = *bounds.first;
    resource.highest = *bounds.second;
    return handle;
}
rhi::Buffer Renderer::frame_vertices(std::span<const rhi::Vertex> data) {
    if (data.empty()) throw std::invalid_argument("Empty renderer buffer");
    Resource r;
    r.kind = rhi::BufferKind::FrameVertex;
    r.bytes = data.size_bytes();
    return {state_->add_unkept(std::move(r), std::as_bytes(data))};
}
rhi::Buffer Renderer::frame_indices(std::span<const std::uint32_t> data) {
    // The indices are kept: a draw's bounds are checked against them (record), and they are few.
    const auto handle = buffer(rhi::BufferKind::FrameIndex, std::as_bytes(data));
    auto& resource = state_->resources.at(handle.id);
    const auto bounds = std::minmax_element(data.begin(), data.end());
    resource.lowest = *bounds.first;
    resource.highest = *bounds.second;
    return handle;
}

rhi::Buffer Renderer::raw(std::span<const std::byte> bytes) {
    if (bytes.size() % 4) throw std::invalid_argument("Renderer raw buffer is not whole words");
    return buffer(rhi::BufferKind::Raw, bytes);
}

rhi::Texture Renderer::texture(std::uint32_t width, std::uint32_t height, std::span<const std::byte> rgba) {
    if (rgba.size() != image_bytes(width, height)) throw std::invalid_argument("Invalid renderer texture size");
    Resource r;
    r.width = width;
    r.height = height;
    r.data.assign(rgba.begin(), rgba.end());
    return {state_->add(std::move(r))};
}
rhi::Texture Renderer::material_texture(std::uint32_t width, std::uint32_t height, std::span<const std::byte> rgba) {
    if (rgba.size() != image_bytes(width, height)) throw std::invalid_argument("Invalid renderer material size");
    Resource r;
    r.width = width;
    r.height = height;
    r.material = true;
    r.data.assign(rgba.begin(), rgba.end());
    return {state_->add(std::move(r))};
}
rhi::Texture Renderer::image(const assets::Image& image) {
    if (!texture_image_complete(image)) throw std::invalid_argument("Incomplete renderer image");
    static_assert(static_cast<std::uint32_t>(assets::PixelFormat::BC7) == static_cast<std::uint32_t>(rhi::TextureFormat::BC7));
    Resource r;
    r.width = image.width;
    r.height = image.height;
    r.image = image;
    return {state_->add(std::move(r))};
}
bool Renderer::has_texture(rhi::Texture texture) const {
    const auto it = state_->resources.find(texture.id);
    return it != state_->resources.end() && it->second.width != 0;
}
void Renderer::release(rhi::Buffer buffer) { state_->release(buffer.id, false); }
void Renderer::release(rhi::Texture texture) { state_->release(texture.id, true); }

void Renderer::restart(bool vsync) {
    auto& s = *state_;
    s.options.vsync = vsync ? 1 : 0;
    try {
        s.create();
    } catch (const std::exception& e) {
        if (!s.defer_recovery) throw;
        s.loss = std::string("Restarting renderer: ") + e.what();
        throw DeviceLost(s.loss);
    }
}

void Renderer::defer_recovery() { state_->defer_recovery = true; }
const std::string& Renderer::device_lost_reason() const { return state_->loss; }

bool Renderer::present(std::uint32_t width, std::uint32_t height, std::span<const rhi::Draw> draws,
                       const float (&clear)[4], std::span<std::uint8_t> capture, const rhi::Effects* effects,
                       const rhi::Rings* rings, const rhi::Flora* flora, const rhi::Actors* actors,
                       const rhi::Zone* zone, const rhi::Objects* objects) {
    auto& s = *state_;
    // A frame that was not drawn (no surface, refused, lost) leaves the atlas without what the host planned for it.
    struct Drawn {
        State& state;
        bool ok = false;
        ~Drawn() {
            if (!ok) ++state.shadow_epoch;
        }
    } drawn{s};
    if (!width || !height) return false;
    if (draws.size() > std::numeric_limits<std::uint32_t>::max() ||
        (!capture.empty() && capture.size() != image_bytes(width, height)))
        throw std::invalid_argument("Invalid renderer frame size");
    s.options.width = width;
    s.options.height = height;
    rhi::Frame frame{};
    if (effects) {
        const auto prefix = std::uint64_t{effects->shadow_count} + effects->reflection_count;
        if (prefix > draws.size() || (effects->shadow_count && !effects->shadow_size) || effects->shadow_size > 4096)
            throw std::invalid_argument("Invalid renderer pass range");
        if (effects->shadow_keep && (!keeps_shadows() || effects->shadow_keep > 15 || !effects->shadow_size))
            throw std::invalid_argument("Invalid renderer kept cascades");
        bool overlay = false;
        for (std::size_t i = 0; i < draws.size(); ++i) {
            const auto blend = draws[i].blend;
            if (blend == rhi::Blend::Overlay) overlay = true;
            if ((overlay && (i < prefix || blend != rhi::Blend::Overlay)) ||
                (i < effects->shadow_count && blend != rhi::Blend::Opaque && blend != rhi::Blend::Cutout))
                throw std::invalid_argument("Invalid renderer pass order");
        }
    }
    if (rings && (rings->count > rhi::Rings::kMax || rings->world_end > draws.size() ||
                  rings->draw_at > draws.size() || rings->world_end > rings->draw_at))
        throw std::invalid_argument("Invalid renderer rings");
    if (flora && flora->draw_count) {
        bool valid = flora->draw_count <= rhi::Flora::kMaxDraws && flora->texture_count <= rhi::Flora::kMaxTextures &&
                     flora->draw_at <= draws.size() && flora->lighting && flora->lighting_bytes &&
                     flora->lighting_bytes % 4 == 0 && flora->frame && flora->frame_bytes >= 24 &&
                     flora->frame_bytes % 4 == 0 && flora->plants && flora->plant_count;
        for (std::uint32_t i = 0; valid && i < flora->draw_count; ++i) {
            const auto& d = flora->draws[i];
            valid = d.lawn <= 1 && d.vertices && std::uint64_t{d.first} + d.count <= flora->plant_count;
        }
        if (!valid) throw std::invalid_argument("Invalid renderer flora");
    }
    if (actors && actors->part_count && (!draws_actors() || !s.valid(*actors, draws.size(), effects)))
        throw std::invalid_argument("Invalid renderer actors");
    if (zone && zone->run_count && (!draws_zone() || !s.valid(*zone, draws.size(), effects)))
        throw std::invalid_argument("Invalid renderer zone");
    if (objects && objects->part_count && (!draws_objects() || !s.valid(*objects, draws.size(), effects)))
        throw std::invalid_argument("Invalid renderer objects");
    frame.effects = effects;
    frame.rings = rings && rings->count ? rings : nullptr;
    frame.msaa = msaa_;
    frame.width = width;
    frame.height = height;
    std::copy_n(clear, 4, frame.clear);
    frame.capture = capture.empty() ? nullptr : capture.data();
    frame.count = static_cast<std::uint32_t>(draws.size());
    for (int attempt = 0;; ++attempt) {
        if (!s.loss.empty()) throw DeviceLost(s.loss);
        if (!s.device) throw DeviceLost("Renderer device is unavailable");
        s.record(draws);
        frame.draws = s.commands.data();
        frame.flora = s.record(flora);
        frame.actors = s.record(actors);
        frame.zone = s.record(zone);
        frame.objects = s.record(objects);
        rhi::Error error{};
        const auto result = s.device->submit(s.device->self, frame, error);
        if (result == rhi::Status::Ok) {
            drawn.ok = true;
            return true;
        }
        if (result == rhi::Status::Skip) return false;
        if (result != rhi::Status::DeviceLost) fail("Presenting renderer frame", error);
        if (s.defer_recovery) s.loss = "Device lost presenting renderer frame";
        if (attempt != 0 || s.defer_recovery) {
            error.status = result;
            fail("Presenting renderer frame", error);
        }
        restart(s.options.vsync != 0);
    }
}

} // namespace hailstone::render
