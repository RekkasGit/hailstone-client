// Mesh tangents (assets/mesh_tangents.h): the texture's u direction per vertex, welded, handed, or none.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "assets/mesh_tangents.h"

using namespace hailstone;
using namespace hailstone::assets;

namespace {

struct TestMesh {
    std::vector<glm::vec3> positions, normals;
    std::vector<glm::vec2> uvs;
    std::vector<std::uint32_t> indices;

    std::uint32_t add(glm::vec3 p, glm::vec2 uv, glm::vec3 n = {0, 0, 1}) {
        positions.push_back(p);
        normals.push_back(n);
        uvs.push_back(uv);
        return static_cast<std::uint32_t>(positions.size() - 1);
    }
    std::vector<glm::vec4> tangents() const { return mesh_tangents(positions, normals, uvs, indices); }
};

bool near(const glm::vec4& a, const glm::vec4& b, float eps = 1e-4f) {
    return glm::all(glm::lessThan(glm::abs(a - b), glm::vec4(eps)));
}

} // namespace

TEST_CASE("mesh_tangents: a flat quad's tangent runs along u, its bitangent along v") {
    TestMesh m;
    // u along +x, v along +y on a floor facing +z: right-handed (cross(n, t) = +y = the v direction).
    const auto a = m.add({0, 0, 0}, {0, 0}), b = m.add({4, 0, 0}, {1, 0}), c = m.add({4, 4, 0}, {1, 1}),
               d = m.add({0, 4, 0}, {0, 1});
    m.indices = {a, b, c, a, c, d};
    for (const auto& t : m.tangents()) CHECK(near(t, {1, 0, 0, 1}));
}

TEST_CASE("mesh_tangents: the winding does not change the tangent or its handedness") {
    TestMesh m;
    const auto a = m.add({0, 0, 0}, {0, 0}), b = m.add({4, 0, 0}, {1, 0}), c = m.add({4, 4, 0}, {1, 1});
    m.indices = {a, c, b};
    for (const auto& t : m.tangents()) CHECK(near(t, {1, 0, 0, 1}));
}

TEST_CASE("mesh_tangents: a texture mirrored in v is left-handed") {
    TestMesh m;
    // v runs down -y: the bitangent is -cross(n, t).
    const auto a = m.add({0, 0, 0}, {0, 1}), b = m.add({4, 0, 0}, {1, 1}), c = m.add({4, 4, 0}, {1, 0});
    m.indices = {a, b, c};
    for (const auto& t : m.tangents()) CHECK(near(t, {1, 0, 0, -1}));
}

TEST_CASE("mesh_tangents: the tangent is square to the vertex's own normal") {
    TestMesh m;
    const glm::vec3 n = glm::normalize(glm::vec3(1, 0, 1));
    const auto a = m.add({0, 0, 0}, {0, 0}, n), b = m.add({4, 0, 0}, {1, 0}, n), c = m.add({4, 4, 0}, {1, 1}, n);
    m.indices = {a, b, c};
    for (const auto& t : m.tangents()) {
        CHECK(std::abs(glm::dot(glm::vec3(t), n)) < 1e-5f);
        CHECK(std::abs(glm::length(glm::vec3(t)) - 1.0f) < 1e-5f);
        CHECK(t.w == 1.0f);
    }
}

TEST_CASE("mesh_tangents: collapsed texture coordinates give no tangent") {
    TestMesh m;
    const auto a = m.add({0, 0, 0}, {0.5f, 0.5f}), b = m.add({4, 0, 0}, {0.5f, 0.5f}), c = m.add({4, 4, 0}, {0.5f, 0.5f});
    m.indices = {a, b, c};
    for (const auto& t : m.tangents()) CHECK(t == glm::vec4(0.0f));
}

TEST_CASE("mesh_tangents: a mirrored seam's shared vertices have none, the rest keep theirs") {
    TestMesh m;
    // Two squares side by side sharing the edge x = 4, the texture mirrored across it (u back down to 0).
    const auto a = m.add({0, 0, 0}, {0, 0}), b = m.add({4, 0, 0}, {1, 0}), c = m.add({4, 4, 0}, {1, 1}),
               d = m.add({0, 4, 0}, {0, 1}), e = m.add({8, 0, 0}, {0, 0}), f = m.add({8, 4, 0}, {0, 1});
    m.indices = {a, b, c, a, c, d, b, e, f, b, f, c};
    const auto t = m.tangents();
    CHECK(near(t[a], {1, 0, 0, 1}));
    CHECK(near(t[d], {1, 0, 0, 1}));
    CHECK(t[b] == glm::vec4(0.0f));
    CHECK(t[c] == glm::vec4(0.0f));
    CHECK(near(t[e], {-1, 0, 0, -1}));
    CHECK(near(t[f], {-1, 0, 0, -1}));
}

TEST_CASE("mesh_tangents: repeated corners weld across meshes, so a fold shades smoothly") {
    // A ridge: two slopes meeting at x = 4, each its own triangle list with its own copy of the ridge's vertices
    // (as two meshes of a zone), the texture running on over the ridge.
    TestMesh m;
    const glm::vec3 nl = glm::normalize(glm::vec3(-1, 0, 4)), nr = glm::normalize(glm::vec3(1, 0, 4));
    const glm::vec3 ridge_n = glm::vec3(0, 0, 1);
    const auto a = m.add({0, 0, 0}, {0, 0}, nl), b = m.add({4, 0, 1}, {1, 0}, ridge_n), c = m.add({4, 4, 1}, {1, 1}, ridge_n),
               d = m.add({0, 4, 0}, {0, 1}, nl);
    const auto b2 = m.add({4, 0, 1}, {1, 0}, ridge_n), c2 = m.add({4, 4, 1}, {1, 1}, ridge_n),
               e = m.add({8, 0, 0}, {2, 0}, nr), f = m.add({8, 4, 0}, {2, 1}, nr);
    const std::vector<std::uint32_t> left = {a, b, c, a, c, d}, right = {b2, e, f, b2, f, c2};
    const std::span<const std::uint32_t> lists[] = {left, right};
    const auto t = mesh_tangents(m.positions, m.normals, m.uvs, std::span<const std::span<const std::uint32_t>>(lists));
    // Both copies of the ridge get the two slopes' average (level, along +x), not their own slope's.
    CHECK(near(t[b], {1, 0, 0, 1}));
    CHECK(near(t[b2], {1, 0, 0, 1}));
    CHECK(near(t[c2], t[c]));
    // The slopes' far corners follow their own slope.
    const glm::vec3 up_left = glm::normalize(glm::vec3(4, 0, 1));
    CHECK(near(t[a], glm::vec4(up_left - nl * glm::dot(nl, up_left), 1.0f), 1e-3f));
}

TEST_CASE("mesh_tangents: a texture seam (other coordinates at the same place) is not welded") {
    TestMesh m;
    // Two triangles meeting at x = 4, the right one's texture turned a quarter: its tangent runs along +y.
    const auto a = m.add({0, 0, 0}, {0, 0}), b = m.add({4, 0, 0}, {1, 0}), c = m.add({4, 4, 0}, {1, 1});
    const auto b2 = m.add({4, 0, 0}, {5, 5}), c2 = m.add({4, 4, 0}, {6, 5}), e = m.add({8, 0, 0}, {5, 4});
    m.indices = {a, b, c, b2, e, c2};
    const auto t = m.tangents();
    CHECK(near(t[b], {1, 0, 0, 1}));
    CHECK(near(t[b2], {0, 1, 0, 1}));
}

TEST_CASE("mesh_tangents: triangles past the vertices are skipped") {
    TestMesh m;
    const auto a = m.add({0, 0, 0}, {0, 0}), b = m.add({4, 0, 0}, {1, 0}), c = m.add({4, 4, 0}, {1, 1});
    m.indices = {a, b, 99, a, b, c};
    for (const auto& t : m.tangents()) CHECK(near(t, {1, 0, 0, 1}));
}

TEST_CASE("pack_tangent: signed bytes, x lowest") {
    CHECK(pack_tangent({1, 0, 0, 1}) == 0x7f00007fu);
    CHECK(pack_tangent({-1, 0, 0, -1}) == 0x81000081u);
    CHECK(pack_tangent({0, 0, 0, 0}) == 0u);
    CHECK(pack_tangent({0, 2.0f, -0.5f, 1}) == 0x7fc07f00u);
}
