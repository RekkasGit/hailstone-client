#include "assets/m2/m2.h"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <string_view>
#include <tuple>

#include "core/byte_io.h"

// Format: the community's M2 and skin documentation (docs/formats/m2.md, THIRD_PARTY.md), checked against the models
// of a 3.3.5-era data folder and of archives made for it. Knowledge only; no code is taken from anywhere.

namespace hailstone::assets {

namespace {

struct M2Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Version 264, and 272, whose header and skin hold the fields read here at the same places: checked against the ten
// version 272 models of archives made for a 3.3.5-era client (their vertices, normals and textures read sensibly, and
// each skin's arrays tile the file exactly with 48-byte sections and 24-byte batches).
constexpr std::uint32_t kVersions[] = {264, 272};
constexpr std::size_t kHeaderSize = 304;    // version 264's, before the optional texture combiner combos
constexpr std::size_t kMaxEntries = 1u << 24; // more than any real model's, so a damaged count cannot allocate much

// The front faces of an M2's triangles in the model's frame (docs/formats/m2.md "Frame and winding"). Checked against
// 447 models of three folders: 224 wind every triangle counter-clockwise from the side its stored normals point to,
// none mostly clockwise; in the 70 others, 97% of the one-sided triangles do (the rest, and the two-sided ones, are
// cards and thin parts whose normals are smoothed or pointed outward).
constexpr bool kFrontCcw = true;

bool starts_with(std::span<const std::byte> data, std::string_view magic) {
    if (data.size() < magic.size()) return false;
    for (std::size_t i = 0; i < magic.size(); ++i)
        if (std::to_integer<char>(data[i]) != magic[i]) return false;
    return true;
}

// An M2Array: a count and an offset from the file's start, of `size`-byte entries. Checked against the file.
struct Array {
    std::uint32_t count = 0, offset = 0;
};

Array read_array(ByteReader& r, std::size_t entry, std::size_t file_size, const char* what) {
    Array a;
    a.count = r.le<std::uint32_t>();
    a.offset = r.le<std::uint32_t>();
    if (a.count > kMaxEntries) throw M2Error(std::string(what) + ": count out of range");
    if (std::uint64_t{a.offset} + std::uint64_t{a.count} * entry > file_size)
        throw M2Error(std::string(what) + ": past the end of the file");
    return a;
}

Array array_at(std::span<const std::byte> data, std::size_t at, std::size_t entry, const char* what) {
    ByteReader r(data);
    r.seek(at);
    return read_array(r, entry, data.size(), what);
}

ByteReader reader_at(std::span<const std::byte> data, std::uint32_t offset) {
    ByteReader r(data);
    r.seek(offset);
    return r;
}

glm::vec3 vec3(ByteReader& r) {
    const float x = r.f32(), y = r.f32(), z = r.f32();
    return {x, y, z};
}

std::string string_at(std::span<const std::byte> data, Array a) {
    if (a.count == 0) return {};
    ByteReader r = reader_at(data, a.offset);
    return r.fixed_string(a.count); // up to the first NUL
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

} // namespace

std::optional<M2Model> read_m2(std::span<const std::byte> data, std::string* error) {
    try {
        if (starts_with(data, "MD21"))
            throw M2Error("a chunked M2 (MD21), which is not supported yet (versions 264 and 272 only)");
        if (!starts_with(data, "MD20")) throw M2Error("not an M2 file");
        if (data.size() < kHeaderSize) throw M2Error("M2 header cut short");
        ByteReader r(data);
        r.skip(4);
        M2Model m;
        m.version = r.le<std::uint32_t>();
        if (std::find(std::begin(kVersions), std::end(kVersions), m.version) == std::end(kVersions))
            throw M2Error("M2 version " + std::to_string(m.version) + " is not supported (264 and 272 only)");
        m.name = string_at(data, read_array(r, 1, data.size(), "name"));
        m.global_flags = r.le<std::uint32_t>();

        const Array vertices = array_at(data, 60, 48, "vertices");
        r.seek(68);
        m.skin_profiles = r.le<std::uint32_t>();
        const Array textures = array_at(data, 80, 16, "textures");
        const Array materials = array_at(data, 112, 4, "materials");
        const Array texture_lookup = array_at(data, 128, 2, "texture lookup");
        r.seek(160);
        m.bounds_min = vec3(r);
        m.bounds_max = vec3(r);
        m.bounds_radius = r.f32();

        m.vertices.resize(vertices.count);
        ByteReader v = reader_at(data, vertices.offset);
        for (M2Vertex& x : m.vertices) {
            x.position = vec3(v);
            for (auto& w : x.bone_weights) w = v.le<std::uint8_t>();
            for (auto& i : x.bone_indices) i = v.le<std::uint8_t>();
            x.normal = vec3(v);
            for (auto& uv : x.uv) {
                const float s = v.f32(), t = v.f32();
                uv = {s, t};
            }
        }
        m.textures.resize(textures.count);
        ByteReader t = reader_at(data, textures.offset);
        for (M2Texture& x : m.textures) {
            x.type = t.le<std::uint32_t>();
            x.flags = t.le<std::uint32_t>();
            const Array file = read_array(t, 1, data.size(), "texture file name");
            x.file = string_at(data, file);
        }
        m.materials.resize(materials.count);
        ByteReader mr = reader_at(data, materials.offset);
        for (M2Material& x : m.materials) {
            x.flags = mr.le<std::uint16_t>();
            x.blend = mr.le<std::uint16_t>();
        }
        m.texture_lookup.resize(texture_lookup.count);
        ByteReader lr = reader_at(data, texture_lookup.offset);
        for (auto& x : m.texture_lookup) x = lr.le<std::uint16_t>();
        return m;
    } catch (const std::exception& e) {
        // M2Error, or ByteReader's out_of_range on a field past the end.
        if (error) *error = e.what();
    }
    return std::nullopt;
}

std::optional<M2Skin> read_m2_skin(std::span<const std::byte> data, std::string* error) {
    try {
        if (!starts_with(data, "SKIN")) throw M2Error("not an M2 skin file");
        if (data.size() < 48) throw M2Error("skin header cut short");
        M2Skin s;
        const Array vertices = array_at(data, 4, 2, "skin vertices");
        const Array indices = array_at(data, 12, 2, "skin indices");
        const Array sections = array_at(data, 28, 48, "skin sections");
        const Array batches = array_at(data, 36, 24, "skin batches");
        s.vertices.resize(vertices.count);
        ByteReader v = reader_at(data, vertices.offset);
        for (auto& x : s.vertices) x = v.le<std::uint16_t>();
        s.indices.resize(indices.count);
        ByteReader i = reader_at(data, indices.offset);
        for (auto& x : s.indices) x = i.le<std::uint16_t>();
        s.sections.resize(sections.count);
        ByteReader sr = reader_at(data, sections.offset);
        for (M2Skin::Section& x : s.sections) {
            x.id = sr.le<std::uint16_t>();
            // "Level": the high 16 bits of the starts, kept apart so that the starts fit 16 bits.
            const std::uint32_t level = sr.le<std::uint16_t>();
            x.first_vertex = sr.le<std::uint16_t>() | (level << 16);
            x.vertex_count = sr.le<std::uint16_t>();
            x.first_index = sr.le<std::uint16_t>() | (level << 16);
            x.index_count = sr.le<std::uint16_t>();
            sr.skip(48 - 12); // bones, bone combo, influences, centre bone, centre, sort centre, sort radius
        }
        s.batches.resize(batches.count);
        ByteReader br = reader_at(data, batches.offset);
        for (M2Skin::Batch& x : s.batches) {
            x.flags = br.le<std::uint8_t>();
            x.priority = br.le<std::int8_t>();
            x.shader = br.le<std::uint16_t>();
            x.section = br.le<std::uint16_t>();
            br.skip(2); // the geoset index: the section's again
            x.color = br.le<std::uint16_t>();
            x.material = br.le<std::uint16_t>();
            x.layer = br.le<std::uint16_t>();
            x.texture_count = br.le<std::uint16_t>();
            x.texture_combo = br.le<std::uint16_t>();
            x.uv_combo = br.le<std::uint16_t>();
            x.transparency_combo = br.le<std::uint16_t>();
            x.transform_combo = br.le<std::uint16_t>();
        }
        return s;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
    }
    return std::nullopt;
}

std::string m2_skin_name(std::string_view m2_name) {
    std::string base(m2_name);
    const auto dot = base.find_last_of('.');
    const auto slash = base.find_last_of("\\/");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) base.resize(dot);
    return base + "00.skin";
}

std::optional<Mesh> m2_static_mesh(const M2Model& model, const M2Skin& skin, std::vector<std::string>* skipped,
                                   std::string* error) {
    auto fail = [&](const std::string& why) -> std::optional<Mesh> {
        if (error) *error = why;
        return std::nullopt;
    };
    for (std::uint16_t v : skin.vertices)
        if (v >= model.vertices.size()) return fail("skin vertex past the model's vertices");
    if (skin.indices.size() % 3 != 0) return fail("skin indices not whole triangles");
    for (std::uint16_t i : skin.indices)
        if (i >= skin.vertices.size()) return fail("skin index past the skin's vertices");

    Mesh mesh;
    mesh.name = model.name;
    mesh.front_ccw = kFrontCcw;
    mesh.vertices.reserve(skin.vertices.size());
    for (std::uint16_t k : skin.vertices) {
        const M2Vertex& m = model.vertices[k];
        Vertex v;
        v.position = m.position;
        v.normal = m.normal;
        v.uv = m.uv[0];
        v.uv2 = m.uv[1];
        mesh.vertices.push_back(v);
    }

    std::map<std::string, std::size_t> reasons; // why batches were left out, and how many
    auto skip = [&](const std::string& why) { ++reasons[why]; };
    std::map<std::tuple<std::string, std::uint16_t, std::uint16_t>, std::uint32_t> materials;
    for (const M2Skin::Batch& b : skin.batches) {
        if (b.section >= skin.sections.size()) {
            skip("a batch names no section");
            continue;
        }
        const M2Skin::Section& section = skin.sections[b.section];
        if (std::uint64_t{section.first_index} + section.index_count > skin.indices.size() || section.index_count % 3) {
            skip("a batch's section lies outside the skin's triangles");
            continue;
        }
        if (b.layer != 0) {
            skip("a layer drawn over another (not drawn yet)");
            continue;
        }
        if (b.material >= model.materials.size() || b.texture_combo >= model.texture_lookup.size() ||
            model.texture_lookup[b.texture_combo] >= model.textures.size()) {
            skip("a batch names a material or texture the model does not have");
            continue;
        }
        const M2Material& mat = model.materials[b.material];
        const M2Texture& tex = model.textures[model.texture_lookup[b.texture_combo]];
        if (tex.type != 0 || tex.file.empty()) {
            skip("a replaceable texture (type " + std::to_string(tex.type) + "), which the game's data tables give");
            continue;
        }
        Material out;
        switch (mat.blend) {
        case 0: out.blend = BlendMode::Opaque; break;
        case 1: out.blend = BlendMode::Masked; break; // alpha key: a cut-out
        case 2:                                         // alpha: blended by the texel's alpha, no depth write
            out.blend = BlendMode::Masked;
            out.eqg_shader = EqgShader::Alpha;
            break;
        case 3:
        case 4: out.blend = BlendMode::Additive; break; // added, with or without the texel's alpha
        default:
            skip("blend mode " + std::to_string(mat.blend) + " (modulate), which has no equivalent here yet");
            continue;
        }
        out.two_sided = (mat.flags & 0x4) != 0;
        out.frames = {tex.file};
        out.raw_render_method = (std::uint32_t{mat.flags} << 16) | mat.blend;
        const auto key = std::make_tuple(lower(tex.file), mat.blend, mat.flags);
        auto [found, fresh] = materials.try_emplace(key, static_cast<std::uint32_t>(mesh.materials.size()));
        if (fresh) {
            out.name = tex.file + "#" + std::to_string(mat.blend);
            mesh.materials.push_back(out);
        }
        MeshPart part;
        part.first_index = static_cast<std::uint32_t>(mesh.indices.size());
        part.index_count = section.index_count;
        part.material = found->second;
        part.solid = false; // the look only: collision keeps the zone's own mesh
        for (std::uint32_t i = 0; i < section.index_count; ++i)
            mesh.indices.push_back(skin.indices[section.first_index + i]);
        mesh.parts.push_back(part);
    }
    if (skipped)
        for (const auto& [why, n] : reasons)
            skipped->push_back(why + (n > 1 ? " (" + std::to_string(n) + " batches)" : ""));
    return mesh;
}

} // namespace hailstone::assets
