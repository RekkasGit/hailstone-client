// The renderer module's loader (render/renderer_module.h) and the order the module records a frame in.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "render/renderer_choice.h"
#include "render/renderer_module.h"
#include "scratch_dir.h"

using namespace hailstone;
using namespace hailstone::render;

TEST_CASE("Renderer module: only a complete table is accepted") {
    const SceneApi good{kSceneVersion, "test", [](const SceneSetup&) {},
                        [](const SceneLayout&, const SceneJobs&) {}, []() -> const SceneServices& { std::abort(); }};
    const auto problem = [](const SceneApi& api) { return renderer_problem(&api, "test"); };
    CHECK(problem(good).empty());
    CHECK_FALSE(renderer_problem(nullptr, "test").empty());
    auto api = good;
    SUBCASE("another interface: nothing after the version is read") {
        api.version = kSceneVersion - 1;
        api.name = reinterpret_cast<const char*>(std::uintptr_t{1}); // following it would crash
        CHECK(problem(api) == "it has scene interface 3, the client needs 4");
    }
    SUBCASE("another renderer's file under this name") {
        api.name = "other";
        CHECK(problem(api) == "it is the renderer \"other\"");
    }
    SUBCASE("a missing function") {
        api.record = nullptr;
        CHECK(problem(api).find("incomplete") != std::string::npos);
    }
}

TEST_CASE("Renderer module: a name is never a path") {
    test::ScratchDir directory("renderer_name");
    for (const std::string_view name : {"", ".", "../fixture", "a/b", "a\\b", "a:b", "a.dll", "DX12", "a b", "a-b",
                                        "a\xc3\xa9"}) {
        CAPTURE(name);
        CHECK_THROWS_WITH(load_renderer(directory.path(), name), doctest::Contains("invalid name"));
    }
    CHECK_THROWS_WITH(load_renderer(directory.path(), std::string_view("a\0b", 3)), doctest::Contains("invalid name"));
}

#ifdef HAILSTONE_RENDERER_TREE
TEST_CASE("Renderer module: scene scheduling preserves opaque depth, colour and water dependencies") {
    const RendererChoice choice("vulkan", HAILSTONE_RENDERER_TREE);
    const auto* api = &choice.scene();
    REQUIRE(api->services);
    CHECK(&api->services() == &api->services());
    std::string trace;
    const auto step = [&](char c) { return [&, c] { trace += c; }; };
    const auto lighting = step('l'), previews = step('p'), clouds = step('c'), reflection = step('r'), begin = step('b');
    api->prepare({lighting, previews, clouds, reflection, begin});
    CHECK(trace == "lpcrb");
    const auto sky = step('S'), depth = step('D'), colour = step('C'), objects = step('O'), actors = step('A');
    const auto markers = step('M'), water = step('W'), grass = step('G'), blend = step('B'), effects = step('E');
    const auto finish = step('F');
    // Copying a job must keep the callable, even when the source slot is reassigned.
    SceneJob source = sky;
    const SceneJob copy = source;
    source = depth;
    trace.clear();
    copy();
    CHECK(trace == "S");
    const SceneJobs jobs{sky, depth, colour, objects, actors, markers, water, grass, blend, effects, finish};
    const auto check = [&](SceneLayout options, std::string_view expected) {
        trace.clear();
        api->record(options, jobs);
        CHECK(trace == expected);
    };
    check({}, "SDCOAMGBEF");
    check({true}, "DCSOAMWGBEF");
    check({true, true}, "SDCOAMWGBEF");
    check({true, true, true, true}, "DSOACMWGBEF");
    check({true, false, false, true, true}, "DOACMGSWBEF");
    trace.clear();
    const auto abort_frame = [] { throw std::runtime_error("failed pass"); };
    CHECK_THROWS_AS(api->prepare({lighting, {}, abort_frame, reflection, begin}), std::runtime_error);
    CHECK(trace == "l");
}
#endif
