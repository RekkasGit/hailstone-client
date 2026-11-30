#include "assets/m2/m2.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <stdexcept>
#include <string_view>
#include <tuple>

#include <glm/gtc/matrix_transform.hpp>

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

// ---- animation tracks ----

// A track value as stored: a vec3 as three floats; a rotation as four unsigned 16-bit numbers (x, y, z, w), each
// n / 32767.5 - 1, as the 3.3.5a client decodes them (M2AnimateTrack<M2CompQuat> @0x00828680). A 3.3.5-era wolf's
// keys come out of unit length to 1/18000, and its rest key (0x7fff, 0x7fff, 0x7fff, 0xffff) as the identity.
glm::vec3 decode_value(ByteReader& r, glm::vec3*) { return vec3(r); }
glm::quat decode_value(ByteReader& r, glm::quat*) {
    float c[4];
    for (float& x : c) x = static_cast<float>(r.le<std::uint16_t>()) / 32767.5f - 1.0f;
    return glm::quat(c[3], c[0], c[1], c[2]);
}
constexpr std::size_t stored_size(glm::vec3*) { return 12; }
constexpr std::size_t stored_size(glm::quat*) { return 8; }

// Reads the keys `k` points at in `data` (the model, or an .anim file). Times and values of different numbers: as
// many keys as both have (the client reads them apart and checks neither against the other). Times out of order:
// only the keys from the last one out of order on (docs/unknowns.md), counted in `trimmed`.
template <class T>
void read_keys(std::span<const std::byte> data, typename M2Track<T>::Keys& k, std::uint16_t interpolation,
               std::uint32_t& trimmed) {
    const bool spline = interpolation >= M2Track<T>::kBezier;
    const std::size_t entry = stored_size(static_cast<T*>(nullptr)) * (spline ? 3 : 1);
    if (k.time_count > kMaxEntries || k.value_count > kMaxEntries) throw M2Error("track keys: count out of range");
    if (std::uint64_t{k.time_offset} + std::uint64_t{k.time_count} * 4 > data.size() ||
        std::uint64_t{k.value_offset} + std::uint64_t{k.value_count} * entry > data.size())
        throw M2Error("track keys: past the end of the file");
    const std::uint32_t count = std::min(k.time_count, k.value_count);
    k.times.resize(count);
    ByteReader tr = reader_at(data, k.time_offset);
    for (auto& t : k.times) t = tr.le<std::uint32_t>();
    std::size_t first = 0;
    for (std::size_t i = 1; i < k.times.size(); ++i)
        if (k.times[i] < k.times[i - 1]) first = i;
    k.values.resize(count);
    if (spline) {
        k.in_tangents.resize(k.value_count);
        k.out_tangents.resize(k.value_count);
    }
    ByteReader vr = reader_at(data, k.value_offset);
    for (std::size_t i = 0; i < k.values.size(); ++i) {
        k.values[i] = decode_value(vr, static_cast<T*>(nullptr));
        if (spline) {
            k.in_tangents[i] = decode_value(vr, static_cast<T*>(nullptr));
            k.out_tangents[i] = decode_value(vr, static_cast<T*>(nullptr));
        }
    }
    if (first) {
        const auto drop = static_cast<std::ptrdiff_t>(first);
        k.times.erase(k.times.begin(), k.times.begin() + drop);
        k.values.erase(k.values.begin(), k.values.begin() + drop);
        if (spline) {
            k.in_tangents.erase(k.in_tangents.begin(), k.in_tangents.begin() + drop);
            k.out_tangents.erase(k.out_tangents.begin(), k.out_tangents.begin() + drop);
        }
        ++trimmed;
    }
    k.loaded = true;
}

// A 20-byte track: interpolation, global sequence, and the arrays of each sequence's times and values. The keys of a
// sequence kept in an .anim file are left for read_m2_anim.
template <class T>
void read_track(std::span<const std::byte> data, ByteReader& r, M2Track<T>& t, const std::vector<M2Sequence>& seqs,
                std::uint32_t& trimmed) {
    t.interpolation = r.le<std::uint16_t>();
    t.global_sequence = r.le<std::int16_t>();
    const Array times = read_array(r, 8, data.size(), "track times");
    const Array values = read_array(r, 8, data.size(), "track values");
    if (t.interpolation > M2Track<T>::kHermite)
        throw M2Error("track interpolation " + std::to_string(t.interpolation) + " is not known");
    t.sequences.resize(std::min(times.count, values.count));
    ByteReader tr = reader_at(data, times.offset);
    ByteReader vr = reader_at(data, values.offset);
    for (std::size_t i = 0; i < t.sequences.size(); ++i) {
        auto& k = t.sequences[i];
        k.time_count = tr.le<std::uint32_t>();
        k.time_offset = tr.le<std::uint32_t>();
        k.value_count = vr.le<std::uint32_t>();
        k.value_offset = vr.le<std::uint32_t>();
        // A global sequence's keys, and those of a sequence kept in the model, are here.
        const bool here = t.global_sequence >= 0 || i >= seqs.size() || seqs[i].in_model();
        if (here || k.time_count == 0 || k.value_count == 0) read_keys<T>(data, k, t.interpolation, trimmed);
    }
}

// The keys of sequence `i` from an .anim file, where they are not read yet.
template <class T>
void read_anim_keys(std::span<const std::byte> anim, M2Track<T>& t, std::size_t i, std::uint32_t& trimmed) {
    if (i < t.sequences.size() && !t.sequences[i].loaded)
        read_keys<T>(anim, t.sequences[i], t.interpolation, trimmed);
}

void read_animation(std::span<const std::byte> data, M2Model& m) {
    const Array loops = array_at(data, 20, 4, "global sequences");
    const Array sequences = array_at(data, 28, 64, "sequences");
    const Array bones = array_at(data, 44, 88, "bones");
    m.global_loops.resize(loops.count);
    ByteReader lr = reader_at(data, loops.offset);
    for (auto& x : m.global_loops) x = lr.le<std::uint32_t>();
    m.sequences.resize(sequences.count);
    ByteReader sr = reader_at(data, sequences.offset);
    for (M2Sequence& s : m.sequences) {
        s.id = sr.le<std::uint16_t>();
        s.variation = sr.le<std::uint16_t>();
        s.duration = sr.le<std::uint32_t>();
        s.move_speed = sr.f32();
        s.flags = sr.le<std::uint32_t>();
        s.frequency = sr.le<std::int16_t>();
        sr.skip(2);
        s.replay_min = sr.le<std::uint32_t>();
        s.replay_max = sr.le<std::uint32_t>();
        s.blend_time = sr.le<std::uint32_t>();
        s.bounds_min = vec3(sr);
        s.bounds_max = vec3(sr);
        s.bounds_radius = sr.f32();
        s.next_variation = sr.le<std::int16_t>();
        s.alias_next = sr.le<std::uint16_t>();
    }
    m.bones.resize(bones.count);
    for (std::size_t i = 0; i < m.bones.size(); ++i) {
        M2Bone& b = m.bones[i];
        ByteReader br = reader_at(data, static_cast<std::uint32_t>(bones.offset + i * 88));
        b.key_bone = br.le<std::int32_t>();
        b.flags = br.le<std::uint32_t>();
        b.parent = br.le<std::int16_t>();
        b.submesh = br.le<std::uint16_t>();
        br.skip(4); // a CRC of the bone's name, or distances along its chain
        read_track(data, br, b.translation, m.sequences, m.trimmed_tracks);
        read_track(data, br, b.rotation, m.sequences, m.trimmed_tracks);
        read_track(data, br, b.scale, m.sequences, m.trimmed_tracks);
        b.pivot = vec3(br);
    }
}

// Where track `t` is at in sequence `seq` at `time` (global sequences at `global_time`): its keys, and the time into
// them, or null.
template <class T>
const typename M2Track<T>::Keys* keys_at(const M2Track<T>& t, const M2Model& m, std::size_t seq, std::uint32_t time,
                                         std::uint32_t global_time, std::uint32_t& at) {
    std::size_t index = 0;
    if (t.global_sequence >= 0 && static_cast<std::size_t>(t.global_sequence) < m.global_loops.size()) {
        const std::uint32_t loop = m.global_loops[static_cast<std::size_t>(t.global_sequence)];
        at = loop ? global_time % loop : 0;
    } else {
        index = m2_keyed_sequence(m, seq);
        at = time;
    }
    // A sequence past the track's list plays its first (CM2Model::FindKey @0x008284D0).
    if (index >= t.sequences.size()) index = 0;
    if (t.sequences.empty()) return nullptr;
    const auto& k = t.sequences[index];
    if (!k.loaded || k.times.empty() || k.values.size() != k.times.size()) return nullptr;
    return &k;
}

// The two keys around `at` and how far between them, or a single key (b == a).
struct Span {
    std::size_t a = 0, b = 0;
    float f = 0.0f;
};
Span span_of(const std::vector<std::uint32_t>& times, std::uint32_t at) {
    if (at <= times.front()) return {};
    if (at >= times.back()) return {times.size() - 1, times.size() - 1, 0.0f};
    const auto b = static_cast<std::size_t>(std::upper_bound(times.begin(), times.end(), at) - times.begin());
    const std::size_t a = b - 1;
    const float f = static_cast<float>(at - times[a]) / static_cast<float>(times[b] - times[a]);
    return {a, b, f};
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
        // The animation apart: a model whose animation does not read still gives its mesh.
        try {
            read_animation(data, m);
        } catch (const std::exception& e) {
            m.global_loops.clear();
            m.sequences.clear();
            m.bones.clear();
            m.animation_error = e.what();
        }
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

std::string m2_anim_name(std::string_view m2_name, const M2Sequence& s) {
    std::string base(m2_name);
    const auto dot = base.find_last_of('.');
    const auto slash = base.find_last_of("\\/");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) base.resize(dot);
    char tail[32];
    std::snprintf(tail, sizeof tail, "%04u-%02u.anim", static_cast<unsigned>(s.id), static_cast<unsigned>(s.variation));
    return base + tail;
}

bool read_m2_anim(M2Model& model, std::size_t sequence, std::span<const std::byte> anim, std::string* error) {
    if (sequence >= model.sequences.size()) {
        if (error) *error = "no sequence " + std::to_string(sequence);
        return false;
    }
    if (model.sequences[sequence].in_model()) return true;
    // Read into a copy, kept only when every track's keys fit the file.
    std::vector<M2Bone> bones = model.bones;
    std::uint32_t trimmed = 0;
    try {
        for (M2Bone& b : bones) {
            read_anim_keys(anim, b.translation, sequence, trimmed);
            read_anim_keys(anim, b.rotation, sequence, trimmed);
            read_anim_keys(anim, b.scale, sequence, trimmed);
        }
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
    model.bones = std::move(bones);
    model.trimmed_tracks += trimmed;
    return true;
}

std::size_t m2_keyed_sequence(const M2Model& model, std::size_t sequence) {
    for (std::size_t steps = 0; steps < model.sequences.size() && sequence < model.sequences.size() &&
                                model.sequences[sequence].alias();
         ++steps)
        sequence = model.sequences[sequence].alias_next;
    return sequence;
}

glm::vec3 m2_sample(const M2Track<glm::vec3>& track, const M2Model& model, std::size_t sequence, std::uint32_t time,
                    std::uint32_t global_time, glm::vec3 rest) {
    std::uint32_t at = 0;
    const auto* k = keys_at(track, model, sequence, time, global_time, at);
    if (!k) return rest;
    const Span s = span_of(k->times, at);
    const glm::vec3 p0 = k->values[s.a], p1 = k->values[s.b];
    if (s.a == s.b) return p0;
    const float f = s.f;
    switch (track.interpolation) {
    case M2Track<glm::vec3>::kNone: return p0;
    case M2Track<glm::vec3>::kLinear: return glm::mix(p0, p1, f);
    case M2Track<glm::vec3>::kBezier: {
        // From the key's value by its out tangent and the next key's in tangent, as control points.
        const float g = 1.0f - f;
        return g * g * g * p0 + 3.0f * g * g * f * k->out_tangents[s.a] + 3.0f * g * f * f * k->in_tangents[s.b] +
               f * f * f * p1;
    }
    default: { // hermite: the key's out tangent and the next key's in tangent as slopes
        const float f2 = f * f, f3 = f2 * f;
        return (2 * f3 - 3 * f2 + 1) * p0 + (f3 - 2 * f2 + f) * k->out_tangents[s.a] + (-2 * f3 + 3 * f2) * p1 +
               (f3 - f2) * k->in_tangents[s.b];
    }
    }
}

glm::quat m2_sample(const M2Track<glm::quat>& track, const M2Model& model, std::size_t sequence, std::uint32_t time,
                    std::uint32_t global_time, glm::quat rest) {
    std::uint32_t at = 0;
    const auto* k = keys_at(track, model, sequence, time, global_time, at);
    if (!k) return rest;
    const Span s = span_of(k->times, at);
    if (s.a == s.b || track.interpolation == M2Track<glm::quat>::kNone) return k->values[s.a];
    // Linear, and the splines (not seen on rotations): a lerp of the components, normalized, as the client's
    // C4Quaternion::Nlerp (M2AnimateTrack<M2CompQuat> @0x00828680), which does not turn either key the shorter way.
    const glm::quat q = k->values[s.a] * (1.0f - s.f) + k->values[s.b] * s.f;

    const float len = glm::length(q);
    return len > 0.0f ? q / len : k->values[s.a];
}


std::vector<glm::mat4> m2_pose(const M2Model& model, std::size_t sequence, std::uint32_t time,
                               std::uint32_t global_time) {
    const std::size_t n = model.bones.size();
    std::vector<glm::mat4> out(n, glm::mat4(1.0f));
    std::vector<std::uint8_t> state(n, 0); // 0 not yet, 1 being made (a parent loop), 2 done
    std::function<void(std::size_t)> make = [&](std::size_t i) {
        if (state[i] == 2) return;
        state[i] = 1;
        const M2Bone& b = model.bones[i];
        const glm::vec3 t = m2_sample(b.translation, model, sequence, time, global_time, glm::vec3(0.0f));
        const glm::quat r = m2_sample(b.rotation, model, sequence, time, global_time, glm::quat(1, 0, 0, 0));
        const glm::vec3 s = m2_sample(b.scale, model, sequence, time, global_time, glm::vec3(1.0f));
        glm::mat4 local = glm::translate(glm::mat4(1.0f), b.pivot + t) * glm::mat4_cast(r) *
                          glm::scale(glm::mat4(1.0f), s) * glm::translate(glm::mat4(1.0f), -b.pivot);
        if (b.parent >= 0 && static_cast<std::size_t>(b.parent) < n) {
            const auto p = static_cast<std::size_t>(b.parent);
            if (state[p] == 0) make(p);
            if (state[p] == 2) local = out[p] * local; // a parent loop: the bone is taken as a root
        }
        out[i] = local;
        state[i] = 2;
    };
    for (std::size_t i = 0; i < n; ++i) make(i);
    return out;
}

M2Vertex m2_skin_vertex(const M2Vertex& v, const std::vector<glm::mat4>& bones) {
    glm::vec3 p(0.0f), nrm(0.0f);
    float total = 0.0f;
    for (std::size_t i = 0; i < 4; ++i) {
        if (v.bone_weights[i] == 0 || v.bone_indices[i] >= bones.size()) continue;
        const float w = static_cast<float>(v.bone_weights[i]) / 255.0f;
        const glm::mat4& m = bones[v.bone_indices[i]];
        p += w * glm::vec3(m * glm::vec4(v.position, 1.0f));
        nrm += w * (glm::mat3(m) * v.normal);
        total += w;
    }
    if (total <= 0.0f) return v;
    M2Vertex out = v;
    out.position = p / total;
    if (glm::dot(nrm, nrm) > 0.0f) out.normal = glm::normalize(nrm);
    return out;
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
