#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "render/ground_levels.h"

#include "assets/model.h"

namespace hailstone::assets { struct Image; struct Zone; }

namespace hailstone::render {

assets::Image ground_contacts(const assets::Zone& zone);

// Empty for unsupported models. Each added vertex inherits the placement colour of its source.
struct ClassicCanopy {
    assets::Mesh mesh;
    std::vector<std::uint32_t> sources;
};
ClassicCanopy classic_canopy(const assets::Mesh& mesh);

// A flag flying from a pole (assets::Mesh::cloth), its cloth cut finely enough to ripple (lighting.glsl flag_wave).
struct FlagCloth {
    // The mesh with its cloth's triangles replaced by smaller ones, on vertices of their own behind the mesh's. Each
    // side of the cloth has its own, their normals the resting sheet's on that side.
    assets::Mesh mesh;
    struct Corner {
        std::array<std::uint32_t, 3> vertex{}; // the mesh's vertices it lies between, and its share of each
        glm::vec3 weight{0.0f};
    };
    std::vector<Corner> added;          // each new vertex's
    std::vector<std::uint32_t> sources; // and the nearest of those three
    glm::vec3 fly{1.0f, 0.0f, 0.0f}; // from the pole along the cloth: level, unit length, model space
    float hoist = 0.0f;              // where along it the cloth starts
    float length = 0.0f;             // and how long it is
};
// None for a mesh without cloth, or whose cloth does not stand out sideways from an upright pole at one end of it: a
// banner hanging from a crossbar would ripple from the wrong edge.
std::optional<FlagCloth> flag_cloth(const assets::Mesh& mesh);

struct ZoneGpuVertex {
    glm::vec3 position;
    glm::i16vec2 normal; // octahedral, R16G16_SNORM
    glm::vec2 uv;
    std::uint32_t color;
    glm::vec2 uv2;
    std::uint32_t color2;
    glm::vec4 light_or_sway{0, 0, 0, -1}; // w < 0 for light, detail bounds or motion node. A plant's flutter is nonnegative. A flag's cloth: wave_flag.
    std::uint32_t tangent = 0;

    void set_normal(glm::vec3 n);
    glm::vec3 unpack_normal() const;
    glm::vec4 sway() const { return light_or_sway.w < 0.0f ? glm::vec4(0.0f) : light_or_sway; }
};
static_assert(sizeof(ZoneGpuVertex) == 60);

// The wind's data on a placed flag's new vertices, the last of `vertices` (the whole of flag.mesh as placed by
// `transform`), and their baked colours blended between the corners'. In light_or_sway (lighting.glsl flag_wave):
// xy the level direction across the cloth, 1 + the flag's own phase (0..1) long; z how far along the cloth, as a share
// of its length, negated (always below 0, which no plant's is); w the cloth's length in world units.
void wave_flag(const FlagCloth& flag, const glm::mat4& transform, std::span<ZoneGpuVertex> vertices);

// WLD terrain only. Keep the authored UVs for classic lighting.
bool repair_timber_uvs(std::vector<ZoneGpuVertex>& vertices, std::span<std::uint32_t> indices);

// Three classic West Karana willows stand above the terrain. Only their drawn roots change.
bool floating_willow(std::string_view zone, std::string_view actor, glm::vec3 origin);
void extend_willow_base(std::span<ZoneGpuVertex> vertices, float origin_z);

// For each vertex, the lowest-numbered vertex with the same bytes (itself when there is none before it). Bytes, so
// -0.0 and 0.0 stay two vertices and nothing on screen can change.
std::vector<std::uint32_t> first_equal_vertex(std::span<const ZoneGpuVertex> vertices);

// Reuse the local numbering across chunks. A chunk may reference a handful of vertices spread across the zone.
class ZoneVertexOrder {
public:
    explicit ZoneVertexOrder(std::size_t vertex_count);
    void optimize_opaque(std::span<std::uint32_t> indices);
    void optimize_fetch(std::vector<ZoneGpuVertex>& vertices, std::span<std::uint32_t> indices);

private:
    std::vector<unsigned int> remap_, local_, original_;
};

// optimize_opaque on each range of `indices`, on up to 4 threads. The ranges must not overlap; the result is that of
// one thread.
void optimize_opaque_ranges(std::span<std::uint32_t> indices, std::span<const IndexRange> ranges,
                            std::size_t vertex_count);

} // namespace hailstone::render
