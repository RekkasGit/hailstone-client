#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "render/rhi.h"

namespace hailstone::assets {
struct Image;
}

namespace hailstone::render {

// One owner for a draw-list module's device and its resource names. Names in scene batches and
// UI draw lists stay valid across a device reset. A backend sees only its own handles.
class Renderer {
public:
    Renderer(const rhi::Backend& backend, const rhi::DeviceOptions& options);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    std::string_view name() const;
    // The module draws the characters (rhi::kDrawsActors): give it an rhi::Actors, else their draws.
    bool draws_actors() const;
    // The module draws the zone (rhi::kDrawsZone): give it an rhi::Zone, else its draws.
    bool draws_zone() const;
    // The module draws the world's objects (rhi::kDrawsObjects): give it an rhi::Objects, else their draws.
    bool draws_objects() const;
    // The module keeps its shadow atlas between frames (rhi::kKeepsShadows): a frame may keep cascades in it
    // (rhi::Effects::shadow_keep, render/portable_effects.h keep_shadows).
    bool keeps_shadows() const;
    // Changes whenever the atlas may not hold what the frames before drew: a device made (or made again) and a frame
    // not drawn. Kept cascades are drawn afresh when it changes.
    std::uint64_t shadow_epoch() const;
    rhi::Buffer vertices(std::span<const rhi::Vertex> data);
    rhi::Buffer indices(std::span<const std::uint32_t> data);
    // Made again each frame (rhi::BufferKind::FrameVertex, FrameIndex). No copy of the vertices is kept here: after a
    // device reset they come back as zeros (nothing drawn) until the next frame replaces them.
    rhi::Buffer frame_vertices(std::span<const rhi::Vertex> data);
    rhi::Buffer frame_indices(std::span<const std::uint32_t> data);
    // Bytes the module's shaders read as they are (rhi::BufferKind::Raw): a multiple of four, kept for a reset.
    rhi::Buffer raw(std::span<const std::byte> bytes);
    rhi::Texture texture(std::uint32_t width, std::uint32_t height, std::span<const std::byte> rgba);
    rhi::Texture material_texture(std::uint32_t width, std::uint32_t height, std::span<const std::byte> rgba);
    // An image as it is stored: RGBA8 or a BC format, its levels drawn as they are (prepared already, as
    // render/texture_prepare.h prepares them) and kept for a reset. A module with rhi::Device::image takes it in its own
    // format; else a BC image is decoded to RGBA8 here, its chain uploaded where the module takes one (mipped_texture).
    // Throws std::invalid_argument for an incomplete image (render::texture_image_complete).
    rhi::Texture image(const assets::Image& image);
    bool has_texture(rhi::Texture texture) const;
    void release(rhi::Buffer buffer);
    void release(rhi::Texture texture);

    // A false result means there was no usable surface this frame (e.g. minimized).
    // The optional capture is synchronous. It receives the exact frame presented.
    bool present(std::uint32_t width, std::uint32_t height, std::span<const rhi::Draw> draws,
                 const float (&clear)[4], std::span<std::uint8_t> capture = {},
                 const rhi::Effects* effects = nullptr, const rhi::Rings* rings = nullptr,
                 const rhi::Flora* flora = nullptr, const rhi::Actors* actors = nullptr,
                 const rhi::Zone* zone = nullptr, const rhi::Objects* objects = nullptr);
    void restart(bool vsync);
    // Live clients recover between frames. Standalone tools retry the submission once.
    void defer_recovery();
    const std::string& device_lost_reason() const;
    void set_msaa(std::uint32_t samples) { msaa_ = samples; }

private:
    std::uint32_t msaa_ = 1;
    struct State;
    std::unique_ptr<State> state_;
    rhi::Buffer buffer(rhi::BufferKind kind, std::span<const std::byte> bytes);
};

} // namespace hailstone::render
