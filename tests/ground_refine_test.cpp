// The smoothed ground (assets/ground_refine.h): smooth normals, curved and cut-up ground triangles, no cracks.
#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "assets/ground_refine.h"
#include "assets/zone.h"
#include "game/collision.h"
#include "game_files.h"

using namespace hailstone;
using namespace hailstone::assets;

namespace {

Material material(const std::string& name, BlendMode blend = BlendMode::Opaque) {
    Material m;
    m.name = name;
    m.blend = blend;
    m.frames = {name + ".bmp"};
    return m;
}

// A grid of n x n squares `cell` units wide, its heights from `height`, as WLD terrain: clockwise from above, the
// normals up. Squares with x index below `split` go in `first` (when given), the rest in `second`.
template <class Height>
void heightfield(Mesh& first, Mesh& second, int n, float cell, Height height, int split) {
    auto add = [&](Mesh& m, glm::vec3 p) {
        Vertex v;
        v.position = p;
        v.normal = {0, 0, 1};
        v.uv = {p.x / cell, p.y / cell};
        v.color = 0xff808080u;
        m.vertices.push_back(v);
        return static_cast<std::uint32_t>(m.vertices.size() - 1);
    };
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            Mesh& m = x < split ? first : second;
            auto p = [&](int i, int j) {
                const float fx = static_cast<float>(i) * cell, fy = static_cast<float>(j) * cell;
                return glm::vec3(fx, fy, height(fx, fy));
            };
            const std::uint32_t a = add(m, p(x, y)), b = add(m, p(x + 1, y)), c = add(m, p(x + 1, y + 1)),
                                d = add(m, p(x, y + 1));
            // Clockwise seen from above (+z).
            m.indices.insert(m.indices.end(), {a, c, b, a, d, c});
        }
    for (Mesh* m : {&first, &second}) {
        if (m->indices.empty()) continue;
        MeshPart part;
        part.index_count = static_cast<std::uint32_t>(m->indices.size());
        m->parts = {part};
        if (m->materials.empty()) m->materials = {material("grass")};
    }
}

float hill(float x, float y) {
    const float dx = x - 80.0f, dy = y - 80.0f;
    return 60.0f * std::exp(-(dx * dx + dy * dy) / (2.0f * 45.0f * 45.0f));
}

Zone hill_zone(int split = 99) {
    Zone z;
    Mesh a, b;
    b.materials = {material("dirt")};
    heightfield(a, b, 8, 20.0f, hill, split);
    z.terrain.push_back(a);
    if (!b.indices.empty()) z.terrain.push_back(b);
    return z;
}

std::tuple<std::uint32_t, std::uint32_t, std::uint32_t> bits(const glm::vec3& p) {
    std::uint32_t x, y, zz;
    std::memcpy(&x, &p.x, 4);
    std::memcpy(&y, &p.y, 4);
    std::memcpy(&zz, &p.z, 4);
    return {x, y, zz};
}

// How many drawn triangles use each edge, by its corners' exact positions: a crack shows as an edge used once
// inside the ground.
using EdgeCount = std::map<std::pair<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>,
                                     std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>>,
                           int>;
EdgeCount drawn_edges(const Zone& z) {
    EdgeCount out;
    for (const Mesh& m : z.draw_terrain)
        for (std::size_t i = 0; i + 3 <= m.indices.size(); i += 3)
            for (int k = 0; k < 3; ++k) {
                auto a = bits(m.vertices[m.indices[i + static_cast<std::size_t>(k)]].position);
                auto b = bits(m.vertices[m.indices[i + static_cast<std::size_t>((k + 1) % 3)]].position);
                if (b < a) std::swap(a, b);
                ++out[{a, b}];
            }
    return out;
}

bool on_border(const std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>& t, float lo, float hi) {
    float x, y;
    const std::uint32_t bx = std::get<0>(t), by = std::get<1>(t);
    std::memcpy(&x, &bx, 4);
    std::memcpy(&y, &by, 4);
    return x == lo || x == hi || y == lo || y == hi;
}

void check_closed(const Zone& z, float lo, float hi) {
    int inner_once = 0, border_once = 0;
    for (const auto& [edge, count] : drawn_edges(z)) {
        CHECK(count <= 2);
        if (count != 1) continue;
        if (on_border(edge.first, lo, hi) && on_border(edge.second, lo, hi))
            ++border_once;
        else
            ++inner_once;
    }
    CHECK(inner_once == 0);
    CHECK(border_once > 0);
}

// The lit side of a drawn WLD triangle (clockwise from the front).
glm::vec3 front(const Mesh& m, std::size_t i) {
    const glm::vec3 a = m.vertices[m.indices[i]].position, b = m.vertices[m.indices[i + 1]].position,
                    c = m.vertices[m.indices[i + 2]].position;
    return -glm::cross(b - a, c - a);
}

} // namespace

TEST_CASE("visual floor and patch queries interpolate packed EQG heights but movement keeps the file heights") {
    Zone zone;
    auto& tile = zone.terrain.emplace_back();
    Mesh unused;
    // Enough triangles for both fine indices on the movement mesh. The first square crosses Z zero.
    heightfield(tile, unused, 12, 1.0f, [](float x, float) { return 0.5f * x - 0.22f; }, 12);
    tile.heightmap_terrain = true;
    const auto movement = game::CollisionMesh::build(zone);
    const auto visual = game::CollisionMesh::build_visual(zone);
    CHECK(std::isfinite(movement.triangle_light(0)));
    CHECK(std::isnan(visual.triangle_light(0)));
    for (float x : {0.25f, 0.75f}) {
        const glm::vec3 at(x, 0.4f, 2.0f);
        const auto floor = movement.floor_below(at, 0);
        const auto drawn = visual.visual_surface_below(at);
        const auto coarse = visual.ground_below(at);
        REQUIRE(floor);
        REQUIRE(drawn);
        REQUIRE(coarse);
        CHECK(*floor == doctest::Approx(0.5f * x - 0.22f));
        CHECK(*drawn == doctest::Approx(0.375f * x - 0.125f));
        CHECK(*coarse == doctest::Approx(*drawn));
    }
    std::uint32_t budget = 4096;
    int seen = 0;
    const auto check = [&](const game::CollisionTriangle& t) {
        for (const auto& p : {t.v0, t.v1, t.v2})
            CHECK(p.z == (p.x == 0.0f ? -0.125f : 0.25f));
        ++seen;
        return true;
    };
    REQUIRE(visual.visual_surfaces({0.1f, 0.1f}, {0.9f, 0.9f}, check, budget));
    CHECK(seen == 2);
    tile.heightmap_terrain = false;
    const auto plain = game::CollisionMesh::build_visual(zone).visual_surface_below({0.25f, 0.4f, 2.0f});
    REQUIRE(plain);
    CHECK(*plain == doctest::Approx(-0.095f));
}

TEST_CASE("world geometry visual mesh matches default smoothed drawing while movement keeps original ground") {
    auto zone=hill_zone();
    const auto physics=game::CollisionMesh::build(zone);
    const auto stats=refine_ground(zone); // the same default options selected by ClientApp
    REQUIRE(stats.curved_edges>0);
    const auto visual=game::CollisionMesh::build_visual(zone);
    std::size_t changed=0,checked=0;
    for(const auto& mesh:zone.draw_terrain)
        for(std::size_t index=0;index+2<mesh.indices.size();index+=3) {
            const auto a=mesh.vertices[mesh.indices[index]].position;
            const auto b=mesh.vertices[mesh.indices[index+1]].position;
            const auto c=mesh.vertices[mesh.indices[index+2]].position;
            if(!(glm::cross(a-b,c-b).z>0))continue;
            const auto at=(a+b+c)/3.0f;
            const auto rendered=visual.visual_surface_below({at.x,at.y,at.z+10});
            REQUIRE(rendered);
            CHECK(*rendered==doctest::Approx(at.z).epsilon(.00001));
            const auto original=physics.floor_below({at.x,at.y,at.z+10},0);
            REQUIRE(original);
            if(std::abs(*original-*rendered)>.001f)++changed;
            ++checked;
        }
    CHECK(checked>stats.ground_triangles);
    CHECK(changed>0); // querying the original collision would visibly disagree with the uploaded smooth mesh
    zone.draw_terrain.clear();zone.draw_terrain_source.clear(); // geometry selection changes on zone rebuild
    const auto unsmoothed=game::CollisionMesh::build_visual(zone);
    const glm::vec3 query{53,67,100};
    REQUIRE(physics.floor_below(query,0));
    REQUIRE(unsmoothed.visual_surface_below(query));
    CHECK(*unsmoothed.visual_surface_below(query)==*physics.floor_below(query,0));
}

TEST_CASE("flat ground keeps its triangles and gets normals straight up") {
    Zone z;
    Mesh a, b;
    heightfield(a, b, 4, 20.0f, [](float, float) { return 5.0f; }, 99);
    for (auto& v : a.vertices) v.normal = glm::normalize(glm::vec3(0.3f, 0.0f, 1.0f)); // the file's, tilted
    z.terrain.push_back(a);
    const auto s = refine_ground(z);
    CHECK(s.ground_triangles == 32);
    CHECK(s.triangles == 32);
    CHECK(s.curved_edges == 0);
    CHECK(s.max_offset == 0.0f);
    REQUIRE(z.draw_terrain.size() == 1);
    CHECK(z.draw_terrain[0].indices.size() == a.indices.size());
    for (std::size_t i = 0; i < z.draw_terrain[0].indices.size(); ++i) {
        const auto& v = z.draw_terrain[0].vertices[z.draw_terrain[0].indices[i]];
        CHECK(v.normal.z == doctest::Approx(1.0f));
        CHECK(v.position.z == 5.0f);
    }
}

TEST_CASE("a hill is cut up and curved, within the offset, without cracks") {
    Zone z = hill_zone();
    GroundRefineOptions o;
    o.max_offset = 1.0f;
    const auto s = refine_ground(z, o);
    CHECK(s.ground_triangles == 128);
    CHECK(s.curved_edges > 100);
    CHECK(s.triangles > 4 * s.ground_triangles);
    CHECK(s.max_offset > 0.1f);
    CHECK(s.max_offset <= 1.0f + 1e-3f);
    check_closed(z, 0.0f, 160.0f);
    // Every drawn triangle faces the way its terrain triangle does, and maps back to it.
    const Mesh& in = z.terrain[0];
    const Mesh& out = z.draw_terrain[0];
    REQUIRE(z.draw_terrain_source[0].size() == out.indices.size() / 3);
    for (std::size_t t = 0; t < z.draw_terrain_source[0].size(); ++t) {
        const std::uint32_t src = z.draw_terrain_source[0][t];
        REQUIRE(src < in.indices.size() / 3);
        CHECK(glm::dot(front(out, t * 3), front(in, src * 3)) > 0.0f);
    }
    // Smaller offsets hold too.
    o.max_offset = 0.25f;
    CHECK(refine_ground(z, o).max_offset <= 0.25f + 1e-3f);
}

TEST_CASE("the smoothed ground meets across meshes and materials without cracks") {
    Zone z = hill_zone(3); // the squares left of x = 60 in one mesh, the rest in another
    REQUIRE(z.terrain.size() == 2);
    const auto s = refine_ground(z);
    CHECK(s.ground_triangles == 128);
    check_closed(z, 0.0f, 160.0f);
}

TEST_CASE("a crease stays sharp and straight") {
    // Two flat planes meeting at a right angle: floor and wall.
    Zone z;
    Mesh m;
    m.materials = {material("stone")};
    auto add = [&](glm::vec3 p, glm::vec3 n) {
        Vertex v;
        v.position = p;
        v.normal = n;
        m.vertices.push_back(v);
        return static_cast<std::uint32_t>(m.vertices.size() - 1);
    };
    const glm::vec3 up(0, 0, 1), side(-1, 0, 0);
    // The floor (x <= 0), clockwise from above; the wall (x = 0, rising), clockwise seen from -x.
    std::uint32_t f0 = add({-20, 0, 0}, up), f1 = add({0, 0, 0}, up), f2 = add({0, 20, 0}, up), f3 = add({-20, 20, 0}, up);
    std::uint32_t w0 = add({0, 0, 0}, side), w1 = add({0, 0, 20}, side), w2 = add({0, 20, 20}, side), w3 = add({0, 20, 0}, side);
    m.indices = {f0, f2, f1, f0, f3, f2, w0, w2, w1, w0, w3, w2};
    MeshPart part;
    part.index_count = 12;
    m.parts = {part};
    z.terrain.push_back(m);
    const auto s = refine_ground(z);
    CHECK(s.curved_edges == 0);
    CHECK(s.triangles == 4);
    CHECK(s.max_offset == 0.0f);
    for (std::size_t i = 0; i < 6; ++i)
        CHECK(z.draw_terrain[0].vertices[z.draw_terrain[0].indices[i]].normal.z == doctest::Approx(1.0f));
    for (std::size_t i = 6; i < 12; ++i)
        CHECK(z.draw_terrain[0].vertices[z.draw_terrain[0].indices[i]].normal.x == doctest::Approx(-1.0f));
}

TEST_CASE("only solid opaque classic ground is smoothed; its edge with the rest stays as it was") {
    // The hill, its middle squares a cut-out and a passable surface: those are drawn as loaded, and the ground
    // round them keeps its edges with them straight and uncut.
    Zone z = hill_zone();
    Mesh& m = z.terrain[0];
    m.materials.push_back(material("fence", BlendMode::Masked));
    const std::uint32_t whole = m.parts[0].index_count;
    // Squares 27..28 (row 3, x 3..4): triangles 54..57.
    MeshPart before = m.parts[0], cut = m.parts[0], water = m.parts[0], after = m.parts[0];
    before.index_count = 54 * 3;
    cut.first_index = 54 * 3;
    cut.index_count = 6;
    cut.material = 1;
    water.first_index = 56 * 3;
    water.index_count = 6;
    water.solid = false;
    after.first_index = 58 * 3;
    after.index_count = whole - after.first_index;
    m.parts = {before, cut, water, after};
    const auto s = refine_ground(z);
    CHECK(s.ground_triangles == 124);
    const Mesh& out = z.draw_terrain[0];
    REQUIRE(out.parts.size() == 4);
    CHECK(out.parts[1].index_count == 6);
    CHECK(out.parts[2].index_count == 6);
    CHECK_FALSE(out.parts[2].solid);
    for (std::uint32_t i = 0; i < 6; ++i) {
        CHECK(out.indices[out.parts[1].first_index + i] == m.indices[cut.first_index + i]);
        CHECK(out.indices[out.parts[2].first_index + i] == m.indices[water.first_index + i]);
    }
    const auto& source = z.draw_terrain_source[0];
    CHECK(source[out.parts[1].first_index / 3] == 54);
    CHECK(source[out.parts[2].first_index / 3 + 1] == 57);
    check_closed(z, 0.0f, 160.0f);
}

TEST_CASE("EQG meshes and zones without ground are left alone") {
    Zone z = hill_zone();
    z.terrain[0].front_ccw = true;
    const auto s = refine_ground(z);
    CHECK(s.ground_triangles == 0);
    CHECK(z.draw_terrain.empty());
    CHECK(z.draw_terrain_source.empty());
}

TEST_CASE("qeytoqrg's smoothed ground has no cracks" * doctest::skip(!hailstone::test::game_dir())) {
    Zone z = load_classic_zone(*hailstone::test::game_dir(), "qeytoqrg");
    const auto s = refine_ground(z);
    MESSAGE("qeytoqrg: ", s.ground_triangles, " ground triangles drawn as ", s.triangles, ", ", s.curved_edges,
            " curved edges, at most ", s.max_offset, " units off");
    CHECK(s.ground_triangles > 1000);
    CHECK(s.triangles > s.ground_triangles);
    CHECK(s.max_offset <= 1.0f + 1e-3f);
    // Every edge the refinement made inside a triangle is shared; the cracks would be curved edges used once.
    std::size_t once = 0, total = 0;
    for (const auto& [edge, count] : drawn_edges(z)) {
        ++total;
        if (count == 1) ++once;
    }
    // The terrain's own open edges (its border, seams with cut-outs and walls) stay, as in the file.
    Zone flat = load_classic_zone(*hailstone::test::game_dir(), "qeytoqrg");
    flat.draw_terrain = flat.terrain;
    std::size_t flat_once = 0;
    for (const auto& [edge, count] : drawn_edges(flat))
        if (count == 1) ++flat_once;
    MESSAGE("edges used once: ", once, " of ", total, " (", flat_once, " in the file)");
    CHECK(once <= flat_once);
}

TEST_CASE("round trunks curves bark between facets and keeps both ends of the trunk fixed") {
    Zone z;
    auto& m = z.terrain.emplace_back();
    m.materials = {material("KBark")};
    for (int i = 0; i < 6; ++i) {
        const float angle = glm::radians(60.0f * static_cast<float>(i));
        for (float h : {0.f, 10.f}) {
            Vertex v;
            v.normal = {std::cos(angle), std::sin(angle), 0};
            v.position = 4.0f * v.normal + glm::vec3(0, 0, h);
            m.vertices.push_back(v);
        }
    }
    for (std::uint32_t a = 0; a < 12; a += 2) {
        const auto b = (a + 2) % 12;
        m.indices.insert(m.indices.end(), {a, a + 1, b, b, a + 1, b + 1});
    }
    m.parts.emplace_back().index_count = 36;
    bool rounded = false;
    SUBCASE("wooden walls keep their sharp corners") { m.materials[0] = material("wood"); }
    SUBCASE("animated bark stays flat") { m.materials[0].frames.push_back("bark2.bmp"); }
    SUBCASE("single frame bark") { rounded = true; }
    CHECK(refine_ground(z).triangles == 12);
    const auto before = drawn_edges(z);
    const auto stats = refine_ground(z, {.round_trunks = true});
    if (!rounded) {
        CHECK(stats.triangles == 12);
        return;
    }
    CHECK(stats.curved_edges == 6);
    CHECK(stats.max_offset > 0.1f);
    CHECK(stats.max_offset <= 1.f);
    CHECK(m.vertices.size() == 12);
    const auto after = drawn_edges(z);
    for (const auto& [edge, count] : before)
        if (count == 1) CHECK(after.contains(edge));
    for (const auto& [edge, count] : after)
        if (count == 1) CHECK(before.contains(edge));
}

TEST_CASE("wall bevels share their seam across meshes and leave collision and the outer boundary intact") {
    Zone z;
    const glm::vec3 a(0, 0, 0), b(0, 0, 10);
    auto wall = [&](glm::vec3 p, glm::vec3 q, glm::vec3 r, glm::vec3 normal) {
        Mesh& m = z.terrain.emplace_back();
        m.materials = {material("stone")};
        for (const auto& pos : {p, q, r}) {
            Vertex v;
            v.position = pos;
            v.normal = normal;
            v.uv = {pos.x + pos.y, pos.z};
            m.vertices.push_back(v);
        }
        m.indices = {0, 1, 2};
        m.parts.emplace_back().index_count = 3;
    };
    wall(a, b, {-10, 0, 0}, {0, 1, 0});
    wall(b, a, {0, -10, 0}, {1, 0, 0});
    GroundRefineOptions options;
    options.wall_bevels = true;
    SUBCASE("concave corner") {
        for (auto& m : z.terrain) {
            std::swap(m.indices[0], m.indices[1]);
            for (auto& v : m.vertices) v.normal = -v.normal;
        }
        CHECK(refine_ground(z, options).beveled_edges == 0);
    }
    SUBCASE("thin wall, masked wall or third incident face") {
        SUBCASE("thin") { z.terrain[1].vertices[2].position.y = -0.5f; }
        SUBCASE("masked") { z.terrain[1].materials[0].blend = BlendMode::Masked; }
        SUBCASE("non-manifold") { wall(a, b, {-3, 0, 0}, {0, 1, 0}); }
        CHECK(refine_ground(z, options).beveled_edges == 0);
    }
    SUBCASE("a narrow post gets the same smaller inset on both faces") {
        z.terrain[1].vertices[2].position.y = -1.f;
        const auto stats = refine_ground(z, options);
        REQUIRE(stats.beveled_edges == 1);
        CHECK(stats.max_offset == doctest::Approx(0.0325).epsilon(0.0001));
        std::size_t boundary = 0;
        for (const auto& [edge, count] : drawn_edges(z))
            if (count == 1) ++boundary;
        CHECK(boundary == 4);
    }
    SUBCASE("convex corner") {
        CHECK(refine_ground(z).triangles == 2);
        const auto original = drawn_edges(z);
        const auto stats = refine_ground(z, options);
        REQUIRE(stats.beveled_edges == 1);
        CHECK(stats.triangles == 14);
        CHECK(stats.max_offset == doctest::Approx(0.065).epsilon(0.0001));
        // The movement ray still meets the original plane, even inside the beveled strip.
        const auto hit = game::CollisionMesh::build(z).first_hit({-0.06f, 1, 5}, {-0.06f, -1, 5}, true);
        REQUIRE(hit);
        CHECK(hit->t == doctest::Approx(0.5f));
        const auto drawn = drawn_edges(z);
        for (const auto& [edge, count] : drawn) {
            REQUIRE(count <= 2);
            if (count == 1) REQUIRE(original.contains(edge));
        }
        for (const auto& [edge, count] : original)
            if (count == 1) REQUIRE(drawn.contains(edge));
        for (std::size_t j = 0; j < 2; ++j) {
            const auto& m = z.draw_terrain[j];
            CHECK(z.terrain[j].vertices.size() == 3);
            CHECK(z.terrain[j].indices.size() == 3);
            REQUIRE(m.parts[0].index_count == 21);
            CHECK(z.draw_terrain_source[j] == std::vector<std::uint32_t>(7, 0));
            for (std::size_t i = 0; i < m.indices.size(); i += 3)
                CHECK(glm::dot(front(m, i), z.terrain[j].vertices[0].normal) > 0.0f);
            for (const auto& v : m.vertices) {
                CHECK(v.uv.y == doctest::Approx(v.position.z));
                CHECK(glm::length(v.normal) == doctest::Approx(1.0f));
            }
        }
        CHECK(refine_ground(z).triangles == 2);
        CHECK(drawn_edges(z) == original);
    }
}

TEST_CASE("North Qeynos wall bevels preserve mesh boundaries" * doctest::skip(!hailstone::test::game_dir())) {
    if (!test::game_file("qeynos2.s3d")) return;
    Zone z = load_classic_zone(*test::game_dir(), "qeynos2");
    const auto base = refine_ground(z);
    const auto original = drawn_edges(z);
    const auto revised = refine_ground(z, {.wall_bevels = true});
    REQUIRE(revised.beveled_edges > 0);
    CHECK(revised.triangles == base.triangles + 12 * revised.beveled_edges);
    const auto beveled = drawn_edges(z);
    std::size_t gaps = 0;
    for (const auto& [edge, count] : beveled)
        if (count == 1 && !original.contains(edge)) ++gaps;
    CHECK(gaps == 0);
}

TEST_CASE("Greater Faydark trunk curves and post bevels keep the existing mesh boundaries" *
          doctest::skip(!hailstone::test::game_dir())) {
    if (!test::game_file("gfaydark.s3d")) return;
    Zone z = load_classic_zone(*test::game_dir(), "gfaydark");
    const auto base = refine_ground(z);
    auto original = drawn_edges(z);
    std::erase_if(original, [](const auto& entry) { return entry.second != 1; });
    const auto revised = refine_ground(z, {.wall_bevels = true, .round_trunks = true});
    CHECK(revised.beveled_edges > 0);
    CHECK(revised.curved_edges > base.curved_edges);
    CHECK(revised.max_offset <= 1.001f);
    auto updated = drawn_edges(z);
    std::erase_if(updated, [](const auto& entry) { return entry.second != 1; });
    CHECK((updated == original));
}
