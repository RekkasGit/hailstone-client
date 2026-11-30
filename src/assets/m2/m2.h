#pragma once

// M2 models (docs/formats/m2.md), versions 264 and 272 with an external skin file (<name>00.skin): the models of a
// 3.3.5-era data folder and of the archives made for it (docs/m2wmo.md "Checked against"). Read: the vertices in their
// rest pose, the skin's triangles, a material per batch, and the skeleton's animation (sequences, global sequences,
// bones and their tracks, the sequences kept in .anim files read on request). Particles, ribbons, lights and cameras
// are not read yet.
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
#include <glm/gtc/quaternion.hpp>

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

// An animation sequence (a walk, a stand ...). Its tracks' keys are in the model when `in_model()`, else in the file
// m2_anim_name names, read by read_m2_anim; an alias has none and plays the sequence `alias_next` names.
struct M2Sequence {
    std::uint16_t id = 0;        // the animation's kind (0 stand, 4 walk, 5 run ...)
    std::uint16_t variation = 0; // which of the kind's variations
    std::uint32_t duration = 0;  // ms
    float move_speed = 0.0f;
    std::uint32_t flags = 0; // 0x20: its keys are in the model; 0x40: an alias
    std::int16_t frequency = 0;
    std::uint32_t replay_min = 0, replay_max = 0;
    std::uint32_t blend_time = 0; // ms
    glm::vec3 bounds_min{0.0f}, bounds_max{0.0f}; // the box the model stays in while it plays
    float bounds_radius = 0.0f;
    std::int16_t next_variation = -1; // the next sequence of the same id, or -1
    std::uint16_t alias_next = 0;
    bool in_model() const { return (flags & 0x20) != 0; }
    bool alias() const { return (flags & 0x40) != 0; }
};

// An animated value: per sequence, keys at times (ms from the sequence's start, or into a global sequence).
template <class T>
struct M2Track {
    enum Interpolation : std::uint16_t { kNone = 0, kLinear = 1, kBezier = 2, kHermite = 3 };
    std::uint16_t interpolation = kNone;
    std::int16_t global_sequence = -1; // into M2Model::global_loops: the track keeps that clock, not a sequence's
    struct Keys {
        std::vector<std::uint32_t> times;
        std::vector<T> values;
        std::vector<T> in_tangents, out_tangents; // bezier and hermite only, one a key
        bool loaded = false;                      // false: in an .anim file not read yet
        // Where the keys are: the model, or the sequence's .anim file.
        std::uint32_t time_count = 0, time_offset = 0, value_count = 0, value_offset = 0;
    };
    std::vector<Keys> sequences; // by sequence index; empty: not animated
    bool animated() const {
        for (const Keys& k : sequences)
            if (k.time_count) return true;
        return false;
    }
};

struct M2Bone {
    std::int32_t key_bone = -1; // a named bone (an arm, the head ...), or -1
    std::uint32_t flags = 0;    // 0x8 spherical billboard, 0x10/0x20/0x40 cylindrical, 0x200 transformed
    std::int16_t parent = -1;
    std::uint16_t submesh = 0;
    M2Track<glm::vec3> translation;
    M2Track<glm::quat> rotation;
    M2Track<glm::vec3> scale;
    glm::vec3 pivot{0.0f};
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
    // Animation. A model whose animation cannot be read keeps its mesh: these are empty, with the reason here.
    std::vector<std::uint32_t> global_loops; // ms, a global sequence each
    std::vector<M2Sequence> sequences;
    std::vector<M2Bone> bones;
    std::string animation_error;
    // Tracks whose times were out of order, of which only the keys from the last one out of order on are kept.
    std::uint32_t trimmed_tracks = 0;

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

// The .anim file of sequence `s` of model file `m2_name` ("x\\Wolf.m2", id 69 variation 0 -> "x\\Wolf0069-00.anim").
std::string m2_anim_name(std::string_view m2_name, const M2Sequence& s);
// Reads the keys of sequence `sequence` from its .anim file's bytes into every bone track. False with *error set when
// the file does not fit the model (nothing of it is kept). A sequence in the model, or already read: true at once.
bool read_m2_anim(M2Model& model, std::size_t sequence, std::span<const std::byte> anim, std::string* error = nullptr);
// The sequence whose keys `sequence` plays: itself, or the one its alias chain ends at.
std::size_t m2_keyed_sequence(const M2Model& model, std::size_t sequence);

// A track's value in sequence `sequence` (after its aliases) at `time` ms into it, or into the global sequence the
// track keeps, at `global_time` ms from any start. Before its first key the first, after its last the last; keys not
// read (an .anim not loaded) or none: `rest`.
glm::vec3 m2_sample(const M2Track<glm::vec3>& track, const M2Model& model, std::size_t sequence, std::uint32_t time,
                    std::uint32_t global_time, glm::vec3 rest);
glm::quat m2_sample(const M2Track<glm::quat>& track, const M2Model& model, std::size_t sequence, std::uint32_t time,
                    std::uint32_t global_time, glm::quat rest);

// Each bone's matrix, model space to model space, in sequence `sequence` at `time` ms (global sequences at
// `global_time`): the parent's, then the bone's translation, rotation and scale about its pivot. Billboards are not
// turned to a camera. A vertex's posed place is the sum of its bones' matrices times it, by its weights
// (m2_skin_vertex).
std::vector<glm::mat4> m2_pose(const M2Model& model, std::size_t sequence, std::uint32_t time,
                               std::uint32_t global_time = 0);
// `v` posed by `bones` (m2_pose's): position and normal. A vertex with no weight, or a bone past the list, is left.
M2Vertex m2_skin_vertex(const M2Vertex& v, const std::vector<glm::mat4>& bones);


// The static mesh of `model` with `skin`, in the model's own frame (x forward, y left, z up: the zone's handedness, so
// only a scale and a turn place it), front faces as Mesh::front_ccw says. One part per drawn batch, each with a
// material of its texture (by file name, frames[0]) and blend. A batch is left out, and its reason added to
// `skipped`, when it is a layer over another, its texture is not a file (a replaceable texture), or its blend has no
// equivalent here (modulate): docs/formats/m2.md "What is drawn". nullopt with *error set when the skin does not fit
// the model.
std::optional<Mesh> m2_static_mesh(const M2Model& model, const M2Skin& skin,
                                   std::vector<std::string>* skipped = nullptr, std::string* error = nullptr);

} // namespace hailstone::assets
