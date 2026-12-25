// Hailstone's own scenes (assets/client_scene.h): scene.txt read, a folder loaded as a zone, and the one that ships
// (scenes/select), whole and with a floor under the character.

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#include "assets/client_scene.h"
#include "assets/gltf_mesh.h"
#include "assets/texture.h"
#include "assets/zone_fires.h"
#include "game/collision.h"
#include "scratch_dir.h"

using namespace hailstone;
using namespace hailstone::assets;
using hailstone::test::ScratchDir;

namespace {

void write_file(const std::filesystem::path& p, std::string_view text) {
    std::ofstream(p, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
}

// A square of `material` at z 0, ten units a side.
void write_square(const std::filesystem::path& p, const std::string& material) {
    Mesh m;
    m.front_ccw = true;
    for (glm::vec2 c : {glm::vec2(-5, -5), glm::vec2(5, -5), glm::vec2(5, 5), glm::vec2(-5, 5)}) {
        Vertex v;
        v.position = glm::vec3(c, 0.0f);
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    Material mat;
    mat.name = material;
    mat.frames = {"Stone.dds"};
    m.materials = {mat};
    m.parts = {{0, 6, 0, true}};
    const auto bytes = write_glb(m);
    write_file(p, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

} // namespace

TEST_CASE("client scene: scene.txt's lines are read") {
    const auto s = parse_client_scene("# a comment\r\n"
                                      "scene a.glb\n\n"
                                      "place tree.glb 1 -2 3.5 20 90 # turned\n"
                                      "material rock blend Snow.dds mask.dds\n"
                                      "material wall bump wall_n.dds\n"
                                      "material lamp glow\n"
                                      "material water fall 0 -0.5 0.1 -0.25\n"
                                      "material leaf passable\n"
                                      "flame_texture fire.dds\nflame 1 2 3 1.5 2.5\n"
                                      "light 1 2 3 1 0.5 0.25 40\n"
                                      "hour 17.5\nsky 3\nfog 255 0 51 10 900\nkey 0.5 0.25 1");
    REQUIRE(s);
    CHECK(s->scenes == std::vector<std::string>{"a.glb"});
    REQUIRE(s->placed.size() == 1);
    CHECK(s->placed[0].position == glm::vec3(1.0f, -2.0f, 3.5f));
    CHECK(s->placed[0].scale == 20.0f);
    CHECK(s->placed[0].turn == 90.0f);
    REQUIRE(s->materials.size() == 5);
    CHECK(s->materials[0].first == "snow.dds");
    CHECK(s->materials[3].slide == glm::vec4(0.0f, -0.5f, 0.1f, -0.25f));
    REQUIRE(s->flames.size() == 1);
    CHECK(s->flames[0].height == 2.5f);
    REQUIRE(s->lights.size() == 1);
    CHECK(s->lights[0].radius == 40.0f);
    CHECK(s->look.hour == 17.5f);
    CHECK(s->look.sky == 3);
    CHECK(s->look.fog_color.b == doctest::Approx(0.2f));
    CHECK(s->look.fog_far == 900.0f);
    CHECK(s->look.key_light == glm::vec3(0.5f, 0.25f, 1.0f));
}

TEST_CASE("client scene: a line it does not understand is refused with its number") {
    std::string error;
    for (const char* bad : {"scene ../a.glb", "scene a.obj", "scene .glb", "place a.glb 1 2 3 0 0", "place a.glb 1 2 3 4",
                            "material a", "material a shiny", "material a bump x/y.dds", "light 1 2 3 1 1 1 nan",
                            "light 1 2 3 1 1 1 0", "flame 1 2 3 1 1 1", "hour 25", "sky 1.5", "sky 256", "fog 1 2 3 9 9",
                            "key 1 -1 1", "nonsense"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse_client_scene("scene a.glb\n" + std::string(bad), &error));
        CHECK(error.find("line 2") != std::string::npos);
    }
    CHECK_FALSE(parse_client_scene("hour 12", &error)); // no geometry
    CHECK_FALSE(parse_client_scene("scene a.glb\nflame 1 2 3 1 1", &error));
    // Cut anywhere, it is read or refused, never more.
    const std::string whole = "scene a.glb\nmaterial rock blend snow.dds mask.dds\nlight 1 2 3 1 0.5 0.25 40\nfog 1 2 3 4 5\n";
    for (std::size_t n = 0; n <= whole.size(); ++n) (void)parse_client_scene(std::string_view(whole).substr(0, n));
}

TEST_CASE("client scene: a folder loads as a zone") {
    ScratchDir dir("client-scene");
    write_square(dir.path() / "ground.glb", "ground");
    write_square(dir.path() / "lamp.glb", "lamp");
    for (const char* f : {"stone.dds", "stone_n.dds", "fire.dds"}) write_file(dir.path() / f, "dds");
    const std::string text = "scene ground.glb\nplace lamp.glb 0 0 4 2 90\nplace lamp.glb 9 0 4 1 0\n"
                             "material ground bump stone_n.dds\nmaterial lamp glow\n"
                             "flame_texture fire.dds\nflame 1 2 3 1.5 2.5\nhour 18\n";
    write_file(dir.path() / "scene.txt", text);
    const Zone zone = load_client_scene(dir.path(), "Test_Scene");
    CHECK(zone.name == "test_scene");
    REQUIRE(zone.look);
    CHECK(zone.look->hour == 18.0f);
    REQUIRE(zone.terrain.size() == 1);
    CHECK(zone.terrain[0].parts[0].solid);
    CHECK(zone.terrain[0].materials[0].effect.normal_map == "stone_n.dds");
    CHECK(zone.placements.size() == 3); // two lamps, a flame
    CHECK_FALSE(zone.objects.at("LAMP").parts[0].solid);
    CHECK(zone.objects.at("LAMP").materials[0].eqg_shader == EqgShader::AddAlpha);
    CHECK(zone.read_file("STONE.dds"));
    CHECK(zone.read_file("stone_n.dds"));
    // The modern lighting finds the flame where it was put.
    const auto fires = placement_fires(zone);
    REQUIRE(fires.size() == 1);
    CHECK(fires[0].base.z == doctest::Approx(3.0f));
    CHECK(fires[0].height == doctest::Approx(2.5f).epsilon(0.15)); // place_flame's own margin
    // The ground is solid, the lamp over it is not.
    const auto floor = game::CollisionMesh::build(zone).floor_below({0.0f, 0.0f, 10.0f}, 0.0f);
    REQUIRE(floor);
    CHECK(*floor == doctest::Approx(0.0f));

    CHECK_THROWS_AS(load_client_scene(dir.path(), "x", [] { return true; }), ZoneLoadCancelled);
    std::filesystem::remove(dir.path() / "stone_n.dds");
    CHECK_THROWS_AS(load_client_scene(dir.path(), "x"), std::runtime_error);
}

TEST_CASE("client scene: the character select scene that ships loads whole") {
    const Zone zone = load_client_scene(HAILSTONE_SOURCE_DIR "/scenes/select", kSelectSceneZone);
    REQUIRE(zone.look);
    for (const auto& [name, data] : zone.generated_files) {
        CAPTURE(name);
        std::string error;
        const auto image = decode_texture(data, {}, &error);
        REQUIRE_MESSAGE(image, error);
        CHECK(image->mips.size() > 1);
    }
    CHECK(placement_fires(zone).size() == 2);
    // The model is dropped from 0, 0, 1 (ClientApp::switch_model_player): there is a floor there, and room all round.
    const auto mesh = game::CollisionMesh::build(zone);
    for (glm::vec2 at : {glm::vec2(0, 0), glm::vec2(4, 0), glm::vec2(0, 4), glm::vec2(-4, -4)}) {
        const auto floor = mesh.floor_below(glm::vec3(at, 1.0f), 0.0f);
        REQUIRE(floor);
        CHECK(*floor == doctest::Approx(0.0f).epsilon(0.01));
    }
    // An EQG normal map's blue is read as stored: two-channel ones would turn the surface inside out.
    for (const auto& m : zone.terrain[0].materials)
        if (!m.effect.normal_map.empty()) {
            const auto map = decode_texture(zone.generated_files.at(m.effect.normal_map));
            REQUIRE(map);
            CHECK(map->format != PixelFormat::BC5);
        }
}
