// M2 models (assets/m2/m2.h, assets/m2/m2_models.h, docs/formats/m2.md): the model and skin read back, the static
// mesh and what it leaves out, refusals, damaged files, the .m2ref and placements.txt files, and models drawn in a
// zone through the extension's loaders and zone hook. The files are built here; none of a game's.

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "assets/character.h"
#include "assets/item_model_hooks.h"
#include "assets/m2/m2.h"
#include "assets/m2/m2_models.h"
#include "assets/model_overrides.h"
#include "assets/mpq/mpq_archive_set.h"
#include "assets/texture_overrides.h"
#include "assets/zone.h"
#include "core/byte_io.h"
#include "game/appearance.h"
#include "game/sound_rules.h"
#include "mpq/mpq_writer.h"
#include "scratch_dir.h"

using namespace hailstone;
using namespace hailstone::assets;

namespace {

void put32(std::vector<std::byte>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::byte>((v >> (8 * i)) & 0xff);
}

// Appends `data` (aligned to 16) and points the array at `field` to it with `count` entries.
void put_array(std::vector<std::byte>& b, std::size_t field, std::uint32_t count, const std::vector<std::byte>& data) {
    while (b.size() % 16) b.push_back(std::byte{0});
    put32(b, field, count);
    put32(b, field + 4, count ? static_cast<std::uint32_t>(b.size()) : 0);
    b.insert(b.end(), data.begin(), data.end());
}

struct TestM2 {
    std::string magic = "MD20";
    std::uint32_t version = 264;
    std::string name = "Crate";
    std::vector<M2Vertex> vertices;
    std::vector<M2Texture> textures;
    std::vector<M2Material> materials;
    std::vector<std::uint16_t> texture_lookup;
};

std::vector<std::byte> make_m2(const TestM2& m) {
    std::vector<std::byte> b(304);
    std::memcpy(b.data(), m.magic.data(), 4);
    put32(b, 4, m.version);
    std::vector<std::byte> name(m.name.size() + 1);
    std::memcpy(name.data(), m.name.data(), m.name.size());
    put_array(b, 8, static_cast<std::uint32_t>(name.size()), name);
    put32(b, 68, 1); // one skin profile
    ByteWriter v;
    for (const M2Vertex& x : m.vertices) {
        for (float f : {x.position.x, x.position.y, x.position.z}) v.f32(f);
        for (auto w : x.bone_weights) v.le(w);
        for (auto i : x.bone_indices) v.le(i);
        for (float f : {x.normal.x, x.normal.y, x.normal.z}) v.f32(f);
        for (const auto& uv : x.uv) {
            v.f32(uv.x);
            v.f32(uv.y);
        }
    }
    put_array(b, 60, static_cast<std::uint32_t>(m.vertices.size()), v.take());
    // Textures: the entries first, then each file name, the entries' arrays pointing at them.
    while (b.size() % 16) b.push_back(std::byte{0});
    const std::size_t entries = b.size();
    put32(b, 80, static_cast<std::uint32_t>(m.textures.size()));
    put32(b, 84, static_cast<std::uint32_t>(entries));
    b.resize(b.size() + m.textures.size() * 16);
    for (std::size_t i = 0; i < m.textures.size(); ++i) {
        put32(b, entries + i * 16, m.textures[i].type);
        put32(b, entries + i * 16 + 4, m.textures[i].flags);
        std::vector<std::byte> file(m.textures[i].file.size() + 1);
        std::memcpy(file.data(), m.textures[i].file.data(), m.textures[i].file.size());
        put_array(b, entries + i * 16 + 8, static_cast<std::uint32_t>(file.size()), file);
    }
    ByteWriter mat;
    for (const M2Material& x : m.materials) {
        mat.le(x.flags);
        mat.le(x.blend);
    }
    put_array(b, 112, static_cast<std::uint32_t>(m.materials.size()), mat.take());
    ByteWriter lookup;
    for (auto x : m.texture_lookup) lookup.le(x);
    put_array(b, 128, static_cast<std::uint32_t>(m.texture_lookup.size()), lookup.take());
    return b;
}

struct TestSection {
    std::uint16_t id = 0, level = 0, first_vertex = 0, vertex_count = 0, first_index = 0, index_count = 0;
};

std::vector<std::byte> make_skin(const std::vector<std::uint16_t>& vertices, const std::vector<std::uint16_t>& indices,
                                 const std::vector<TestSection>& sections, const std::vector<M2Skin::Batch>& batches) {
    std::vector<std::byte> b(48);
    std::memcpy(b.data(), "SKIN", 4);
    ByteWriter v;
    for (auto x : vertices) v.le(x);
    put_array(b, 4, static_cast<std::uint32_t>(vertices.size()), v.take());
    ByteWriter i;
    for (auto x : indices) i.le(x);
    put_array(b, 12, static_cast<std::uint32_t>(indices.size()), i.take());
    ByteWriter s;
    for (const TestSection& x : sections) {
        for (auto f : {x.id, x.level, x.first_vertex, x.vertex_count, x.first_index, x.index_count}) s.le(f);
        s.zeros(36);
    }
    put_array(b, 28, static_cast<std::uint32_t>(sections.size()), s.take());
    ByteWriter bt;
    for (const M2Skin::Batch& x : batches) {
        bt.le(x.flags);
        bt.le(x.priority);
        bt.le(x.shader);
        bt.le(x.section);
        bt.le(x.section); // geoset index
        bt.le(x.color);
        bt.le(x.material);
        bt.le(x.layer);
        bt.le(x.texture_count);
        bt.le(x.texture_combo);
        bt.le(x.uv_combo);
        bt.le(x.transparency_combo);
        bt.le(x.transform_combo);
    }
    put_array(b, 36, static_cast<std::uint32_t>(batches.size()), bt.take());
    return b;
}

M2Vertex vertex(glm::vec3 p, glm::vec2 uv) {
    M2Vertex v;
    v.position = p;
    v.normal = {0.0f, 0.0f, 1.0f};
    v.uv = {uv, uv * 0.5f};
    return v;
}

// A unit quad in the z = 0 plane, counter-clockwise from above, and a triangle above it, each its own section.
TestM2 crate() {
    TestM2 m;
    m.vertices = {vertex({0, 0, 0}, {0, 0}), vertex({1, 0, 0}, {1, 0}), vertex({1, 1, 0}, {1, 1}),
                  vertex({0, 1, 0}, {0, 1}), vertex({0, 0, 2}, {0, 0}), vertex({1, 0, 2}, {1, 0}),
                  vertex({0, 1, 2}, {0, 1})};
    m.textures = {{0, 3, "World\\Crates\\Crate.blp"}, {11, 0, ""}};
    m.materials = {{0, 0}, {0x4, 2}, {0, 5}};
    m.texture_lookup = {0, 1};
    return m;
}

std::vector<std::byte> crate_skin(const std::vector<M2Skin::Batch>& batches) {
    return make_skin({0, 1, 2, 3, 4, 5, 6}, {0, 1, 2, 0, 2, 3, 4, 5, 6}, {{0, 0, 0, 4, 0, 6}, {1, 0, 4, 3, 6, 3}},
                     batches);
}

M2Skin::Batch batch(std::uint16_t section, std::uint16_t material, std::uint16_t texture_combo,
                    std::uint16_t layer = 0) {
    M2Skin::Batch b;
    b.section = section;
    b.material = material;
    b.texture_combo = texture_combo;
    b.layer = layer;
    b.texture_count = 1;
    return b;
}

std::string error_of_m2(const std::vector<std::byte>& bytes) {
    std::string why;
    CHECK_FALSE(read_m2(bytes, &why));
    return why;
}

void write_bytes(const std::filesystem::path& p, const std::vector<std::byte>& b) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary)
        .write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

void write_text(const std::filesystem::path& p, std::string_view text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
}

} // namespace

TEST_CASE("M2: a version 264 model and its skin read back") {
    std::string why;
    const auto m = read_m2(make_m2(crate()), &why);
    REQUIRE_MESSAGE(m, why);
    CHECK(m->version == 264);
    CHECK(m->name == "Crate");
    CHECK(m->skin_profiles == 1);
    REQUIRE(m->vertices.size() == 7);
    CHECK(m->vertices[2].position == glm::vec3(1, 1, 0));
    CHECK(m->vertices[2].normal == glm::vec3(0, 0, 1));
    CHECK(m->vertices[2].uv[1] == glm::vec2(0.5f, 0.5f));
    REQUIRE(m->textures.size() == 2);
    CHECK(m->textures[0].file == "World\\Crates\\Crate.blp");
    CHECK(m->textures[0].flags == 3);
    CHECK(m->textures[1].type == 11);
    CHECK(m->textures[1].file.empty());
    CHECK(m->materials[1].blend == 2);
    CHECK(m->texture_lookup == std::vector<std::uint16_t>{0, 1});

    // A section's starts take the "level" as their high 16 bits.
    const auto skin = read_m2_skin(make_skin({0}, {0, 0, 0}, {{7, 2, 5, 1, 9, 3}}, {batch(0, 1, 0, 2)}), &why);
    REQUIRE_MESSAGE(skin, why);
    REQUIRE(skin->sections.size() == 1);
    CHECK(skin->sections[0].id == 7);
    CHECK(skin->sections[0].first_vertex == (2u << 16) + 5u);
    CHECK(skin->sections[0].first_index == (2u << 16) + 9u);
    CHECK(skin->sections[0].index_count == 3);
    REQUIRE(skin->batches.size() == 1);
    CHECK(skin->batches[0].material == 1);
    CHECK(skin->batches[0].layer == 2);
    CHECK(m2_skin_name("World\\Crates\\Crate.m2") == "World\\Crates\\Crate00.skin");
    CHECK(m2_skin_name("crate") == "crate00.skin");
}

TEST_CASE("M2: the static mesh, a part a batch, and what is left out") {
    const auto m = read_m2(make_m2(crate()));
    REQUIRE(m);
    // The quad opaque and alpha-blended two-sided (one material each), the triangle with a replaceable texture,
    // a modulated batch, a layer over another and a batch naming no section.
    const auto skin = read_m2_skin(crate_skin({batch(0, 0, 0), batch(0, 1, 0), batch(1, 0, 1), batch(0, 2, 0),
                                               batch(0, 0, 0, 1), batch(5, 0, 0), batch(0, 0, 0)}));
    REQUIRE(skin);
    std::vector<std::string> skipped;
    std::string why;
    const auto mesh = m2_static_mesh(*m, *skin, &skipped, &why);
    REQUIRE_MESSAGE(mesh, why);
    CHECK(mesh->front_ccw);
    CHECK(mesh->vertices.size() == 7);
    CHECK(mesh->vertices[4].position == glm::vec3(0, 0, 2));
    REQUIRE(mesh->parts.size() == 3); // the opaque quad twice (one material), the blended quad once
    CHECK(mesh->materials.size() == 2);
    CHECK(mesh->parts[0].material == mesh->parts[2].material);
    CHECK(mesh->parts[0].index_count == 6);
    CHECK_FALSE(mesh->parts[0].solid);
    CHECK(mesh->indices.size() == 18);
    const Material& opaque = mesh->materials[mesh->parts[0].material];
    CHECK(opaque.blend == BlendMode::Opaque);
    CHECK(opaque.frames == std::vector<std::string>{"World\\Crates\\Crate.blp"});
    CHECK_FALSE(opaque.two_sided);
    const Material& blended = mesh->materials[mesh->parts[1].material];
    CHECK(blended.blend == BlendMode::Masked);
    CHECK(blended.eqg_shader == EqgShader::Alpha);
    CHECK(blended.two_sided);
    REQUIRE(skipped.size() == 4);
    auto has = [&](std::string_view part) {
        return std::any_of(skipped.begin(), skipped.end(),
                           [&](const std::string& s) { return s.find(part) != s.npos; });
    };
    CHECK(has("replaceable texture (type 11)"));
    CHECK(has("blend mode 5"));
    CHECK(has("layer drawn over another"));
    CHECK(has("names no section"));

    // The other blends: alpha key a cut-out, the two adds additive.
    for (auto [blend, expected] : {std::pair{1, BlendMode::Masked}, std::pair{3, BlendMode::Additive},
                                   std::pair{4, BlendMode::Additive}}) {
        TestM2 t = crate();
        t.materials = {{0, static_cast<std::uint16_t>(blend)}};
        const auto tm = read_m2(make_m2(t));
        REQUIRE(tm);
        const auto tmesh = m2_static_mesh(*tm, *skin);
        REQUIRE(tmesh);
        REQUIRE_FALSE(tmesh->materials.empty());
        CHECK(tmesh->materials[0].blend == expected);
    }
}

TEST_CASE("M2: a skin that does not fit the model, and what is not read, are refused by name") {
    const auto m = read_m2(make_m2(crate()));
    REQUIRE(m);
    std::string why;
    auto bad_vertex = read_m2_skin(make_skin({0, 9}, {0, 1, 1}, {{0, 0, 0, 2, 0, 3}}, {batch(0, 0, 0)}));
    REQUIRE(bad_vertex);
    CHECK_FALSE(m2_static_mesh(*m, *bad_vertex, nullptr, &why));
    CHECK(why.find("vertex past") != std::string::npos);
    auto bad_index = read_m2_skin(make_skin({0, 1}, {0, 1, 5}, {{0, 0, 0, 2, 0, 3}}, {batch(0, 0, 0)}));
    REQUIRE(bad_index);
    CHECK_FALSE(m2_static_mesh(*m, *bad_index, nullptr, &why));
    CHECK(why.find("index past") != std::string::npos);

    TestM2 chunked = crate();
    chunked.magic = "MD21";
    CHECK(error_of_m2(make_m2(chunked)).find("chunked M2 (MD21)") != std::string::npos);
    TestM2 old = crate();
    old.version = 263;
    CHECK(error_of_m2(make_m2(old)).find("version 263") != std::string::npos);
    TestM2 cata = crate();
    cata.version = 272;
    CHECK(read_m2(make_m2(cata)));
    auto huge = make_m2(crate());
    put32(huge, 60, 0x7fffffff);
    CHECK(error_of_m2(huge).find("count out of range") != std::string::npos);
    auto past = make_m2(crate());
    put32(past, 64, 0x7ffffff0);
    CHECK(error_of_m2(past).find("past the end") != std::string::npos);
    CHECK(error_of_m2(std::vector<std::byte>(100, std::byte{0})).find("not an M2") != std::string::npos);
    CHECK_FALSE(read_m2_skin(std::vector<std::byte>(100, std::byte{0})));
}

TEST_CASE("M2: damaged models and skins are refused or read, never past their end (run it under HAILSTONE_SANITIZE)") {
    const auto good_m2 = make_m2(crate());
    const auto good_skin = crate_skin({batch(0, 0, 0), batch(1, 1, 0)});
    std::mt19937 rng(20261202);
    for (int i = 0; i < 600; ++i) {
        auto m2 = good_m2;
        auto skin = good_skin;
        auto& target = (i % 2) ? m2 : skin;
        const std::size_t span = (rng() % 3 == 0) ? target.size() : std::min<std::size_t>(target.size(), 320);
        for (int k = 0, n = 1 + static_cast<int>(rng() % 3); k < n; ++k)
            target[rng() % span] = static_cast<std::byte>(rng() & 0xff);
        const auto model = read_m2(m2);
        const auto s = read_m2_skin(skin);
        if (model && s)
            if (const auto mesh = m2_static_mesh(*model, *s))
                for (std::uint32_t index : mesh->indices) CHECK(index < mesh->vertices.size());
    }
    for (std::size_t cut = 0; cut < good_m2.size(); cut += 11)
        (void)read_m2(std::vector<std::byte>(good_m2.begin(), good_m2.begin() + static_cast<std::ptrdiff_t>(cut)));
}

TEST_CASE("M2: .m2ref and placements.txt files") {
    std::string why;
    auto ref = parse_m2ref("# a tree\nmodel = World\\Trees\\Tree01.m2\nscale = 3.5 # bigger\nturn = -90\n", &why);
    REQUIRE_MESSAGE(ref, why);
    CHECK(ref->model == "World\\Trees\\Tree01.m2");
    CHECK(ref->scale == 3.5f);
    CHECK(ref->turn == -90.0f);
    ref = parse_m2ref("FILE = sub/tree.m2\r\n", &why);
    REQUIRE_MESSAGE(ref, why);
    CHECK(ref->file == std::filesystem::path("sub/tree.m2"));
    CHECK(ref->scale == 1.0f);
    CHECK_FALSE(parse_m2ref("scale = 2\n", &why));
    CHECK(why.find("needs one of") != std::string::npos);
    CHECK_FALSE(parse_m2ref("model = a.m2\nfile = b.m2\n", &why));
    CHECK_FALSE(parse_m2ref("model = a.m2\nscale = -1\n", &why));
    CHECK(why.find("line 2") != std::string::npos);
    CHECK_FALSE(parse_m2ref("model = a.m2\ncolour = red\n", &why));
    CHECK(why.find("unknown key colour") != std::string::npos);
    CHECK_FALSE(parse_m2ref("just words\n", &why));

    std::vector<std::string> problems;
    const auto objects = parse_placements("# file x y z turn scale\n"
                                          "tree.m2ref 10 -20.5 3\n"
                                          "\n"
                                          "lamp.m2 1 2 3 90 2 # a lamp\n"
                                          "bad.m2 1 2\n"
                                          "bad.m2 1 two 3\n"
                                          "bad.m2 1 2 3 0 0\n",
                                          &problems);
    REQUIRE(objects.size() == 2);
    CHECK(objects[0].file == "tree.m2ref");
    CHECK(objects[0].position == glm::vec3(10, -20.5f, 3));
    CHECK(objects[0].turn == 0.0f);
    CHECK(objects[0].scale == 1.0f);
    CHECK(objects[1].turn == 90.0f);
    CHECK(objects[1].scale == 2.0f);
    REQUIRE(problems.size() == 3);
    CHECK(problems[0].starts_with("line 5:"));
    CHECK(problems[1].find("'two'") != std::string::npos);
    CHECK(problems[2].find("scale") != std::string::npos);

    // A quarter turn counter-clockwise from above takes x to y; the scale applies first.
    Mesh mesh;
    Vertex v;
    v.position = {1, 0, 1};
    v.normal = {1, 0, 0};
    mesh.vertices = {v};
    scale_and_turn(mesh, 2.0f, 90.0f);
    CHECK(mesh.vertices[0].position.x == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(mesh.vertices[0].position.y == doctest::Approx(2.0f));
    CHECK(mesh.vertices[0].position.z == doctest::Approx(2.0f));
    CHECK(mesh.vertices[0].normal.y == doctest::Approx(1.0f));
}

TEST_CASE("M2: models in a zone: replacements from the pack and the archives, added objects, their textures") {
    REQUIRE(register_m2_models());
    test::ScratchDir dir("m2_zone");
    const auto models = dir.path() / "models" / "QeyToqrg"; // any case

    // A loose model beside its skin and texture, in place of TREE1; a .m2ref naming a model in an archive folder, in
    // place of HOUSE1 and added at two places; a .glb-less line, and a model with no skin, left out.
    write_bytes(models / "tree1.m2", make_m2(crate()));
    write_bytes(models / "TREE100.skin", crate_skin({batch(0, 0, 0)}));
    write_bytes(models / "crate.blp", test::mpq_bytes("BLP2 loose texture"));
    TestM2 archived = crate();
    archived.textures = {{0, 0, "World\\Archived\\Wood.blp"}};
    archived.texture_lookup = {0};
    archived.materials = {{0, 1}};
    const auto archives = dir.path() / "archives";
    write_bytes(archives / "models.MPQ",
                test::make_mpq({test::MpqTestFile{"World\\Archived\\House.m2", make_m2(archived), test::MpqPack::Zlib},
                                test::MpqTestFile{"World\\Archived\\House00.skin", crate_skin({batch(0, 0, 0)})},
                                test::MpqTestFile{"World\\Archived\\Wood.blp", test::mpq_bytes("BLP2 archived")}}));
    write_text(models / "house1.m2ref", "model = World\\Archived\\House.m2\nscale = 2\nturn = 90\n");
    write_bytes(models / "noskin.m2", make_m2(crate()));
    write_text(models / "placements.txt", "house1.m2ref 100 200 -5 0 1.5\n"
                                          "house1.m2ref 0 0 0\n"
                                          "missing.m2 1 1 1\n"
                                          "noskin.m2 2 2 2\n");

    Zone zone;
    zone.name = "qeytoqrg";
    Mesh game;
    game.vertices.resize(3);
    zone.objects["TREE1_ACTORDEF"] = game;
    zone.objects["HOUSE1_ACTORDEF"] = game;
    set_mpq_folder(archives);
    texture_overrides().set_folder(dir.path());
    CHECK(apply_model_overrides(zone) == 2);
    m2_zone_hook(zone);
    texture_overrides().set_folder({});
    set_mpq_folder({});

    REQUIRE(zone.draw_objects.contains("TREE1_ACTORDEF"));
    CHECK(zone.draw_objects["TREE1_ACTORDEF"].indices.size() == 6);
    REQUIRE(zone.draw_objects.contains("HOUSE1_ACTORDEF"));
    // Scaled by 2 and turned a quarter: the quad's corner (1, 0, 0) is at (0, 2, 0).
    const Mesh& house = zone.draw_objects["HOUSE1_ACTORDEF"];
    CHECK(house.vertices[1].position.x == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(house.vertices[1].position.y == doctest::Approx(2.0f));
    CHECK(house.materials[0].blend == BlendMode::Masked);
    // The game's meshes stay for collision.
    CHECK(zone.objects["TREE1_ACTORDEF"].vertices.size() == 3);

    // Added: one mesh for house1.m2ref, drawn at both of its places, an empty mesh for collision; the others left out.
    const std::string added = "HAILSTONE_ADDED:house1.m2ref";
    REQUIRE(zone.draw_objects.contains(added));
    REQUIRE(zone.objects.contains(added));
    CHECK(zone.objects[added].vertices.empty());
    CHECK(zone.draw_objects.size() == 3);
    REQUIRE(zone.placements.size() == 2);
    CHECK(zone.placements[0].actor == added);
    CHECK(glm::vec3(zone.placements[0].transform[3]) == glm::vec3(100, 200, -5));
    CHECK(zone.placements[0].transform[0][0] == doctest::Approx(1.5f));
    CHECK(glm::vec3(zone.placements[1].transform[3]) == glm::vec3(0, 0, 0));

    // The textures: the archive's first, else the file of that name beside the models.
    REQUIRE(zone.generated_files.contains("world\\archived\\wood.blp"));
    CHECK(zone.generated_files["world\\archived\\wood.blp"] == test::mpq_bytes("BLP2 archived"));
    REQUIRE(zone.generated_files.contains("world\\crates\\crate.blp"));
    CHECK(zone.generated_files["world\\crates\\crate.blp"] == test::mpq_bytes("BLP2 loose texture"));
    CHECK(zone.read_file("World\\Crates\\Crate.blp") == test::mpq_bytes("BLP2 loose texture"));

    // Without the pack, nothing changes.
    Zone plain;
    plain.name = "qeytoqrg";
    plain.objects["TREE1_ACTORDEF"] = game;
    CHECK(apply_model_overrides(plain) == 0);
    m2_zone_hook(plain);
    CHECK(plain.draw_objects.empty());
    CHECK(plain.placements.empty());
    CHECK(plain.generated_files.empty());
}

TEST_CASE("M2: an .m2ref's texture fills the replaceable slots") {
    test::ScratchDir dir("m2_replaceable");
    write_bytes(dir.path() / "crate.m2", make_m2(crate()));
    write_bytes(dir.path() / "crate00.skin", crate_skin({batch(1, 0, 1)})); // the triangle, texture type 11
    write_text(dir.path() / "plain.m2ref", "file = crate.m2\n");
    write_text(dir.path() / "skinned.m2ref", "file = crate.m2\ntexture = Skins\\Red.blp\n");
    std::string why;
    CHECK_FALSE(load_m2ref_file(dir.path() / "plain.m2ref", &why));
    CHECK(why.find("nothing of it is drawn") != std::string::npos);
    const auto model = load_m2ref_file(dir.path() / "skinned.m2ref", &why);
    REQUIRE_MESSAGE(model, why);
    REQUIRE(model->mesh.parts.size() == 1);
    CHECK(model->mesh.materials[model->mesh.parts[0].material].frames == std::vector<std::string>{"Skins\\Red.blp"});
    CHECK(parse_m2ref("model = a.m2\ntexture = b.blp\n")->texture == "b.blp");
}

TEST_CASE("M2: an .m2ref's roll, tilt, offset and kind") {
    std::string why;
    auto ref = parse_m2ref("file = a.m2\nroll = 90\ntilt = -45.5\noffset = 1 -2 3.5\nkind = Shield\n", &why);
    REQUIRE_MESSAGE(ref, why);
    CHECK(ref->roll == 90.0f);
    CHECK(ref->tilt == -45.5f);
    CHECK(ref->offset == glm::vec3(1, -2, 3.5f));
    CHECK(ref->kind == HeldKind::Shield);
    CHECK(parse_m2ref("file = a.m2\n")->kind == HeldKind::Default);
    CHECK_FALSE(parse_m2ref("file = a.m2\noffset = 1 2\n", &why));
    CHECK(why.find("offset") != std::string::npos);
    CHECK_FALSE(parse_m2ref("file = a.m2\noffset = 1 2 3 4\n"));
    CHECK_FALSE(parse_m2ref("file = a.m2\nkind = spoon\n", &why));
    CHECK(why.find("kind") != std::string::npos);

    // Scale, then roll about x, tilt about y, turn about z, then the offset: (1, 0, 0) tilted a quarter goes to
    // (0, 0, -1); rolled a quarter, (0, 1, 0) goes to (0, 0, 1).
    Mesh mesh;
    Vertex a, b;
    a.position = {1, 0, 0};
    b.position = {0, 1, 0};
    mesh.vertices = {a, b};
    M2Ref place;
    place.scale = 2.0f;
    place.tilt = 90.0f;
    place.roll = 90.0f;
    place.offset = {10, 0, 0};
    place_by_ref(mesh, place);
    CHECK(mesh.vertices[0].position.x == doctest::Approx(10.0f));
    CHECK(mesh.vertices[0].position.z == doctest::Approx(-2.0f));
    // (0, 1, 0) rolled to (0, 0, 1), then tilted to (1, 0, 0), times 2, plus the offset.
    CHECK(mesh.vertices[1].position.x == doctest::Approx(12.0f));
    CHECK(mesh.vertices[1].position.y == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(mesh.vertices[1].position.z == doctest::Approx(0.0f).epsilon(1e-5));
}

TEST_CASE("M2: item models from the pack's items folder: the mesh, its textures and how it is held") {
    REQUIRE(register_m2_models());
    CHECK(m2_item_number("IT1000000000.m2ref") == 1000000000u);
    CHECK(m2_item_number("it63.M2") == 63u);
    CHECK(m2_item_number("IT63.glb") == 0u);
    CHECK(m2_item_number("IT.m2") == 0u);
    CHECK(m2_item_number("IT6x.m2") == 0u);
    CHECK(m2_item_number("IT99999999999.m2") == 0u); // past 32 bits
    CHECK(m2_item_number("sword.m2") == 0u);

    test::ScratchDir dir("m2_items");
    const auto items = dir.path() / "Items"; // any case
    write_bytes(items / "sword.m2", make_m2(crate()));
    write_bytes(items / "sword00.skin", crate_skin({batch(0, 0, 0)}));
    write_bytes(items / "crate.blp", test::mpq_bytes("BLP2 item texture"));
    write_text(items / "IT1000000000.m2ref", "file = sword.m2\nscale = 2\nkind = blade\n");
    write_text(items / "it1000000001.M2REF", "file = sword.m2\nkind = shield\n");
    write_bytes(items / "IT1000000002.m2", make_m2(crate()));
    write_bytes(items / "IT100000000200.skin", crate_skin({batch(0, 0, 0)}));
    write_text(items / "IT1000000003.m2ref", "file = missing.m2\n");

    texture_overrides().set_folder(dir.path());
    const auto blade = find_extra_item_model(1000000000u);
    REQUIRE(blade);
    CHECK(blade->mesh.name == "IT1000000000");
    CHECK(blade->mesh.front_ccw);
    CHECK(blade->mesh.indices.size() == 6);
    CHECK(blade->mesh.vertices[1].position.x == doctest::Approx(2.0f)); // scaled
    CHECK(find_extra_item_model(1000000002u)); // a loose .m2 with its skin
    CHECK_FALSE(find_extra_item_model(1000000003u)); // its model is missing: logged, nothing
    CHECK_FALSE(find_extra_item_model(1000000004u));
    // The texture the model names, from the file of that name in items/.
    CHECK(read_extra_item_file("World\\Crates\\Crate.blp") == test::mpq_bytes("BLP2 item texture"));
    CHECK_FALSE(read_extra_item_file("World\\Crates\\Other.blp"));

    // kind steers the game's rules for the number; without one they decide as before.
    CHECK(extra_held_kind(1000000000u) == HeldKind::Blade);
    CHECK(game::held_type(1000000000u) == 2);
    CHECK(game::held_type(1000000001u) == 3);
    CHECK(game::is_shield_model(1000000001u, nullptr));
    CHECK_FALSE(game::is_shield_model(1000000000u, nullptr));
    CHECK(game::held_type(1000000002u) == 1);
    CHECK(game::held_type(5u) == 2);
    CHECK(game::is_shield_model(200u, nullptr));

    // The character library holds it as an item model of that number, its texture read through the source.
    CharacterLibrary lib;
    CHECK(lib.has_item(1000000000u));
    const auto held = lib.item_mesh(1000000000u);
    REQUIRE(held);
    CHECK(held->eqg);
    CHECK(held->mesh.indices.size() == 6);
    CHECK(held->mesh.vertices[0].weights == glm::vec4(1, 0, 0, 0));
    CHECK(lib.read_file("World\\Crates\\Crate.blp") == test::mpq_bytes("BLP2 item texture"));
    CHECK_FALSE(lib.item_mesh(1000000004u));
    CHECK_FALSE(lib.has_item(1000000004u));
    // A low number is a replacement of the game's model of it.
    write_text(items / "IT63.m2ref", "file = sword.m2\nkind = shield\n");
    texture_overrides().set_folder({});
    texture_overrides().set_folder(dir.path());
    CharacterLibrary replaced;
    CHECK(replaced.has_item(63u));
    REQUIRE(replaced.item_mesh(63u));
    CHECK(replaced.item_mesh(63u)->eqg);
    CHECK(game::is_shield_model(63u, nullptr));


    // Another pack (here none): the folder is read again, and nothing is supplied.
    texture_overrides().set_folder({});
    CHECK_FALSE(find_extra_item_model(1000000000u));
    CHECK(extra_held_kind(1000000001u) == HeldKind::Default);
    CHECK_FALSE(game::is_shield_model(1000000001u, nullptr));
}

// HAILSTONE_MPQ_DIR: a real archive folder. Every model it lists (HAILSTONE_M2_SAMPLE=<n>: n of them, spread over the
// list) reads with its skin and gives a static mesh, or none when every batch is left out. What is refused, by why and
// version, and why batches are left out are counted; a refused model fails the test, naming the first of each kind.
TEST_CASE("M2: a real archive folder's models give static meshes") {
    const char* env = std::getenv("HAILSTONE_MPQ_DIR");
    if (!env || !*env) {
        MESSAGE("HAILSTONE_MPQ_DIR is not set: skipped");
        return;
    }
    const auto set = MpqArchiveSet::open(env);
    REQUIRE(set);
    std::vector<std::string> names;
    for (const std::string& n : set->listed_names()) {
        std::string ext = n.size() >= 3 ? n.substr(n.size() - 3) : n;
        for (char& c : ext) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if (ext == ".m2") names.push_back(n);
    }
    std::size_t sample = names.size();
    if (const char* s = std::getenv("HAILSTONE_M2_SAMPLE"); s && *s)
        sample = std::max<std::size_t>(1, std::strtoul(s, nullptr, 10));
    std::size_t meshes = 0, empty = 0, no_skin = 0;
    std::map<std::uint32_t, std::size_t> versions;
    std::map<std::string, std::pair<std::size_t, std::string>> refused, reasons; // count, first model
    const std::size_t step = std::max<std::size_t>(1, names.size() / sample);
    for (std::size_t i = 0; i < names.size(); i += step) {
        const auto m2 = set->read(names[i]);
        if (!m2) continue;
        if (m2->size() >= 8)
            ++versions[std::to_integer<std::uint32_t>((*m2)[4]) | (std::to_integer<std::uint32_t>((*m2)[5]) << 8)];
        auto refuse = [&](const std::string& why) {
            auto& [n, first] = refused[why];
            if (n++ == 0) first = names[i];
        };
        std::string why;
        const auto model = read_m2(*m2, &why);
        if (!model) {
            refuse(why);
            continue;
        }
        const auto skin_bytes = set->read(m2_skin_name(names[i]));
        if (!skin_bytes) {
            ++no_skin;
            continue;
        }
        const auto skin = read_m2_skin(*skin_bytes, &why);
        if (!skin) {
            refuse("skin: " + why);
            continue;
        }
        std::vector<std::string> skipped;
        const auto mesh = m2_static_mesh(*model, *skin, &skipped, &why);
        if (!mesh) {
            refuse("mesh: " + why);
            continue;
        }
        for (std::string s : skipped) {
            if (const auto paren = s.find(" ("); paren != std::string::npos) s.resize(paren);
            auto& [n, first] = reasons[s];
            if (n++ == 0) first = names[i];
        }
        ++(mesh->indices.empty() ? empty : meshes);
    }
    MESSAGE(meshes << " meshes, " << empty << " with every batch left out, " << no_skin << " without a skin file");
    for (const auto& [v, n] : versions) MESSAGE("version " << v << ": " << n);
    for (const auto& [why, seen] : reasons)
        MESSAGE("left out in " << seen.first << " models: " << why << " (" << seen.second << ")");
    for (const auto& [why, seen] : refused)
        FAIL_CHECK("refused " << seen.first << ": " << why << " (" << seen.second << ")");
    CHECK(meshes > 0);
}
