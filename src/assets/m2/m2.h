#pragma once

// M2 models (docs/formats/m2.md), versions 264 and 272 with an external skin file (<name>00.skin): the models of a
// 3.3.5-era data folder and of the archives made for it (docs/m2wmo.md "Checked against"). Read for the static mesh
// only, so far: the vertices in their rest pose, the skin's triangles, and a material per batch. Bones, animation,
// particles, ribbons, lights and cameras are not read yet.
//
// Refused with an error that says why: the chunked kind (MD21), other versions (the older 256 and 263 among them,
// which keep their skins inside the model), and damaged files.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "assets/model.h"

namespace hailstone::assets {

struct M2Vertex {
    glm::vec3 position{0.0f}; // the rest pose, model units
    std::array<std::uint8_t, 4> bone_weights{};
    std::array<std::uint8_t, 4> bone_indices{};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    std::array<glm::vec2, 2> uv{};
};

struct M2Texture {
    std::uint32_t type = 0;  // 0: the file named; else a texture the game's data tables give (not resolved here)
    std::uint32_t flags = 0; // 0x1 wrap in x, 0x2 wrap in y
    std::string file;        // as stored ("World\\...\\Tree.blp"); empty for a type other than 0
};

struct M2Material {
    std::uint16_t flags = 0; // 0x1 unlit, 0x2 unfogged, 0x4 two-sided, 0x8 no depth test, 0x10 no depth write
    std::uint16_t blend = 0; // 0 opaque, 1 alpha key, 2 alpha, 3 no-alpha add, 4 add, 5 modulate, 6 modulate 2x, 7
};

struct M2Model {
    std::uint32_t version = 0;
    std::string name;
    std::uint32_t global_flags = 0;
    std::uint32_t skin_profiles = 0; // skin files <name>00.skin .. ; 00 is the most detailed
    std::vector<M2Vertex> vertices;
    std::vector<M2Texture> textures;
    std::vector<M2Material> materials;
    std::vector<std::uint16_t> texture_lookup; // a batch's texture combo index -> textures
    glm::vec3 bounds_min{0.0f}, bounds_max{0.0f};
    float bounds_radius = 0.0f;
};

struct M2Skin {
    struct Section {
        std::uint16_t id = 0;         // geoset id: kind * 100 + variant (0: always shown)
        std::uint32_t first_vertex = 0, vertex_count = 0;
        // Into M2Skin::indices. The file keeps the starts' high 16 bits apart (its "level"); these are whole.
        std::uint32_t first_index = 0, index_count = 0;
    };
    struct Batch {
        std::uint8_t flags = 0;
        std::int8_t priority = 0;
        std::uint16_t shader = 0;
        std::uint16_t section = 0;    // into sections
        std::uint16_t color = 0xFFFF; // colour animation, 0xFFFF none
        std::uint16_t material = 0;   // into M2Model::materials
        std::uint16_t layer = 0;      // 0: the base layer; more: layers drawn over it
        std::uint16_t texture_count = 0;
        std::uint16_t texture_combo = 0; // into M2Model::texture_lookup
        std::uint16_t uv_combo = 0, transparency_combo = 0, transform_combo = 0;
    };
    std::vector<std::uint16_t> vertices; // the skin's vertex k is the model's vertices[k]
    std::vector<std::uint16_t> indices;  // triangles, three a face, into `vertices`
    std::vector<Section> sections;
    std::vector<Batch> batches;
};

// nullopt with *error set when `data` is not an M2 read here, or is damaged.
std::optional<M2Model> read_m2(std::span<const std::byte> data, std::string* error = nullptr);
std::optional<M2Skin> read_m2_skin(std::span<const std::byte> data, std::string* error = nullptr);

// The skin file that goes with model file `m2_name` ("x\\Tree.m2" -> "x\\Tree00.skin"), profile 0.
std::string m2_skin_name(std::string_view m2_name);

// The static mesh of `model` with `skin`, in the model's own frame (x forward, y left, z up: the zone's handedness, so
// only a scale and a turn place it), front faces as Mesh::front_ccw says. One part per drawn batch, each with a
// material of its texture (by file name, frames[0]) and blend. A batch is left out, and its reason added to
// `skipped`, when it is a layer over another, its texture is not a file (a replaceable texture), or its blend has no
// equivalent here (modulate): docs/formats/m2.md "What is drawn". nullopt with *error set when the skin does not fit
// the model.
std::optional<Mesh> m2_static_mesh(const M2Model& model, const M2Skin& skin,
                                   std::vector<std::string>* skipped = nullptr, std::string* error = nullptr);

} // namespace hailstone::assets
