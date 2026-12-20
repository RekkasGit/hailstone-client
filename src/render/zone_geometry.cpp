#include "render/zone_geometry.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>

#include <meshoptimizer.h>

#include "assets/texture.h"
#include "core/ascii_case.h"

namespace hailstone::render {
namespace {
constexpr auto kUnused = std::numeric_limits<unsigned int>::max();
} // namespace

// Original crossed leaf cards have normals pointing in opposite directions even along the
// same edge. Light them as a crown, with a smaller, drooping layer between the outer cards.
ClassicCanopy classic_canopy(const assets::Mesh& mesh) {
    if (mesh.front_ccw || mesh.sway_heights || mesh.heightmap_terrain || mesh.parts.size() != 2 ||
        mesh.vertices.size() > 128 || mesh.indices.size() > 384) return {};
    const assets::MeshPart* leaves = nullptr;
    bool bark = false;
    for (const auto& part : mesh.parts) {
        if (part.material >= mesh.materials.size() || part.lod_far > 0 || part.index_count == 0 ||
            part.index_count % 3 || std::size_t{part.first_index} + part.index_count > mesh.indices.size()) return {};
        const auto& mat = mesh.materials[part.material];
        if (mat.frames.size() != 1 || mat.eqg_shader != assets::EqgShader::None) return {};
        if (mat.blend == assets::BlendMode::Masked) leaves = &part;
        if (mat.blend == assets::BlendMode::Opaque && iglob("*bark*", mat.frames.front())) bark = true;
    }
    if (!bark || !leaves || leaves->index_count > 48) return {};

    glm::vec3 low(20000.f), high(-20000.f);
    std::array<bool, 128> leaf{};
    for (std::uint32_t j = 0; j < leaves->index_count; ++j) {
        const auto i = mesh.indices[leaves->first_index + j];
        if (i >= mesh.vertices.size()) return {};
        const auto p = mesh.vertices[i].position;
        if (!glm::all(glm::lessThan(glm::abs(p), glm::vec3(20000.f)))) return {};
        low = glm::min(low, p);
        high = glm::max(high, p);
        leaf[i] = true;
    }
    const glm::vec3 span = high - low;
    if (span.x < 2 || span.y < 2 || span.z < 2 || std::min(span.x, span.y) < 0.5f * std::max(span.x, span.y))
        return {};
    for (const auto& part : mesh.parts) {
        if (&part == leaves) continue;
        for (std::uint32_t j = 0; j < part.index_count; ++j) {
            const auto i = mesh.indices[part.first_index + j];
            if (i >= mesh.vertices.size() || leaf[i]) return {};
        }
    }

    ClassicCanopy result;
    result.mesh = mesh;
    auto& out = result.mesh;
    auto inner = *leaves;
    inner.first_index = static_cast<std::uint32_t>(out.indices.size());
    out.parts.push_back(inner);
    const glm::vec3 center = (low + high) * 0.5f;
    // Large overlapping crowns already fill much of the sky. Keep their extra alpha-tested
    // area near the core to limit overdraw in the scene and shadow passes.
    const float large = glm::smoothstep(55.f, 120.f, std::max(span.x, span.y));
    const float width = glm::mix(0.75f, 0.46f, large);
    const float height = glm::mix(0.78f, 0.54f, large);
    std::array<std::uint32_t, 128> copy{};
    for (std::uint32_t i = 0; i < mesh.vertices.size(); ++i) {
        if (!leaf[i]) continue;
        auto v = mesh.vertices[i];
        const auto offset = v.position - center;
        const glm::vec2 radial = 2.f * glm::vec2(offset) / glm::vec2(span);
        const float h = (v.position.z - low.z) / span.z;
        out.vertices[i].normal = glm::normalize(glm::vec3(radial, 0.25f + h));
        // Rotate 45 degrees around the crown, keeping its top and bottom inside the old bounds.
        const glm::vec2 turn = 0.70710678f * glm::vec2(radial.x - radial.y, radial.x + radial.y);
        const float drop = 0.09f * std::min(glm::length(radial), 1.f);
        v.position = center + span * glm::vec3(0.5f * width * turn, (h - 0.5f) * height - drop);
        v.normal = glm::normalize(glm::vec3(turn, 0.2f + 0.9f * h));
        copy[i] = static_cast<std::uint32_t>(out.vertices.size());
        result.sources.push_back(i);
        out.vertices.push_back(v);
    }
    for (std::uint32_t j = 0; j < leaves->index_count; ++j)
        out.indices.push_back(copy[mesh.indices[leaves->first_index + j]]);
    return result;
}

bool floating_willow(std::string_view zone, std::string_view actor, glm::vec3 origin) {
    if (actor != "TREE72_ACTORDEF" || !iequals(zone, "qey2hh1")) return false;
    // The two by the road and a third elsewhere in the zone share the same placement height.
    const glm::vec2 xy(origin);
    return std::abs(origin.z + 3.936f) < 0.01f &&
           (xy == glm::vec2(26, -2369) || xy == glm::vec2(54, -2460) || xy == glm::vec2(-1735, -5223));
}

void extend_willow_base(std::span<ZoneGpuVertex> vertices, float origin_z) {
    // Only the bottom ring lies below the pivot on TREE72 (also the bottom of the generated far cards).
    // The lowest ground is about 9.3 units below that pivot. Leave the lean, crown and sway weights intact.
    for (auto& v : vertices)
        if (v.position.z < origin_z) v.position.z = std::min(v.position.z, origin_z - 11.0f);
}

void ZoneGpuVertex::set_normal(glm::vec3 n) {
    if (!(glm::dot(n, n) > 0.0f)) {
        normal = {0, 0};
        return;
    }
    const glm::vec2 p = assets::octahedral_uv(n) * 2.0f - 1.0f;
    normal = {static_cast<std::int16_t>(meshopt_quantizeSnorm(p.x, 16)),
              static_cast<std::int16_t>(meshopt_quantizeSnorm(p.y, 16))};
}

glm::vec3 ZoneGpuVertex::unpack_normal() const {
    return assets::octahedral_direction(glm::vec2(normal) * (0.5f / 32767.0f) + 0.5f);
}

ZoneVertexOrder::ZoneVertexOrder(std::size_t vertex_count) : remap_(vertex_count, kUnused) {}

void ZoneVertexOrder::optimize_opaque(std::span<std::uint32_t> indices) {
    // Skip small chunks to avoid a separate optimizer allocation for every small prop.
    if (indices.size() < 32 * 3) return;
    local_.clear();
    original_.clear();
    for (const auto index : indices) {
        auto& slot = remap_[index];
        if (slot == kUnused) {
            slot = static_cast<unsigned int>(original_.size());
            original_.push_back(index);
        }
        local_.push_back(slot);
    }
    if (original_.size() < indices.size()) {
        meshopt_optimizeVertexCache(indices.data(), local_.data(), indices.size(), original_.size());
        for (auto& index : indices) index = original_[index];
    }
    for (const auto index : original_) remap_[index] = kUnused;
}

void ZoneVertexOrder::optimize_fetch(std::vector<ZoneGpuVertex>& vertices, std::span<std::uint32_t> indices) {
    assert(vertices.size() == remap_.size());
    if (indices.empty()) {
        vertices.clear();
        return;
    }
    const auto count = meshopt_optimizeVertexFetchRemap(remap_.data(), indices.data(), indices.size(), vertices.size());
    for (auto& index : indices) index = remap_[index];
    // Move the destination along with its vertex. Each swap settles one vertex, leaving unused ones
    // in the tail without allocating a second zone-sized vertex array.
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        while (remap_[i] != kUnused && remap_[i] != i) {
            const auto to = remap_[i];
            std::swap(vertices[i], vertices[to]);
            std::swap(remap_[i], remap_[to]);
        }
    }
    vertices.resize(count);
}

} // namespace hailstone::render
