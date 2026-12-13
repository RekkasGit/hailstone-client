#include <doctest/doctest.h>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>

#include <imgui.h>

#include "app/world_objects.h"
#include "assets/sky.h"
#include "assets/zone.h"
#include "core/game_dir.h"
#include "core/file_writer.h"
#include "core/png_write.h"
#include "core/worker_pool.h"
#include "game/view_distance.h"
#include "net/game_connection.h"
#include "platform/paths.h"
#include "platform/window.h"
#include "render/sky_renderer.h"
#include "render/target_ring_renderer.h"
#include "render/zone_renderer.h"
#include "scratch_dir.h"
#include "ui/imgui_layer.h"
#include "ui/lua/lua_host.h"

namespace {

// Only the test's render() call sees this replacement for volk's entry point. Maps before the selected
// failure go through to the real driver, including the vertex buffer when the index map fails.
struct FailUpload {
    static inline PFN_vkMapMemory real_map;
    static inline int remaining;

    static VKAPI_ATTR VkResult VKAPI_CALL map(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset,
                                             VkDeviceSize size, VkMemoryMapFlags flags, void** p) {
        if (--remaining == 0) return VK_ERROR_MEMORY_MAP_FAILED;
        return real_map(device, memory, offset, size, flags, p);
    }
    explicit FailUpload(int nth) {
        remaining = nth;
        real_map = std::exchange(vkMapMemory, &map);
    }
    ~FailUpload() { vkMapMemory = real_map; }
};

struct FailObjectView {
    static VKAPI_ATTR VkResult VKAPI_CALL fail(VkDevice, const VkImageViewCreateInfo*, const VkAllocationCallbacks*,
                                                VkImageView*) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    PFN_vkCreateImageView original = std::exchange(vkCreateImageView, &fail);
    ~FailObjectView() { vkCreateImageView = original; }
};

struct FailObjectSubmit {
    static VKAPI_ATTR VkResult VKAPI_CALL fail(VkQueue, std::uint32_t, const VkSubmitInfo2*, VkFence) {
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    PFN_vkQueueSubmit2 original = std::exchange(vkQueueSubmit2, &fail);
    ~FailObjectSubmit() { vkQueueSubmit2 = original; }
};

} // namespace

using namespace hailstone;

// Opt in with HAILSTONE_TEST_SHADER_DIR pointing at the built client's shaders. No game files or server needed.
TEST_CASE("Vulkan renderer: zone changes, failed UI uploads and simulated device loss"
          * doctest::skip(!std::getenv("HAILSTONE_TEST_SHADER_DIR"))) {
    const std::filesystem::path shaders(std::getenv("HAILSTONE_TEST_SHADER_DIR"));
    test::ScratchDir data("object_renderer");
    struct ResetPaths {
        ~ResetPaths() { platform::set_data_dir_for_tests({}); }
    } reset;
    platform::set_data_dir_for_tests(data.path());
    platform::WindowDesc desc;
    desc.hidden = true;
    desc.width = 320;
    desc.height = 240;
    platform::Window window(desc);
    render::VkContext vk(window, true);
    render::SceneOptions options;
    options.shadow_size = 512;
    options.light_shadows = 0;
    vk.set_scene_options(options, shaders);
    SUBCASE("Queued JPEG metadata and immediate frame callbacks survive interleaved captures") {
        REQUIRE(vk.can_screenshot());
        const auto draw = [&] {
            REQUIRE(window.poll_events());
            const auto frame = vk.begin_frame_commands();
            REQUIRE(frame);
            vk.begin_scene(*frame, glm::vec4(0.25f, 0.5f, 0.75f, 1.0f));
            REQUIRE(vk.end_frame(*frame).submitted);
        };
        const auto first = data.path() / "first.JpEg";
        const auto second = data.path() / "second.jpg";
        REQUIRE(vk.request_screenshot(first, 0, render::VkContext::ScreenshotMode::File, "first metadata"));
        draw();
        REQUIRE(vk.request_screenshot(second, 0, render::VkContext::ScreenshotMode::File, "second metadata"));
        draw();
        bool called = false, returned = false;
        vk.screenshot_generated(true);
        REQUIRE(vk.request_frame([&](std::vector<std::byte> rgba, std::uint32_t width, std::uint32_t height) {
            CHECK_FALSE(returned);
            CHECK_FALSE(called);
            called = true;
            CHECK(width == 160);
            CHECK(height == 120);
            REQUIRE(rgba.size() == std::size_t{width} * height * 4);
            for (std::size_t i = 3; i < rgba.size(); i += 4) REQUIRE(rgba[i] == std::byte{0xff});
        }, 160));
        draw();
        returned = true;
        REQUIRE(called);
        REQUIRE(vk.wait_idle());
        for (const auto& path : {first, second}) {
            core::file_writer().settle(path);
            std::ifstream file(path, std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(file)), {});
            REQUIRE(bytes.size() > 2);
            CHECK(static_cast<unsigned char>(bytes[0]) == 0xff);
            CHECK(static_cast<unsigned char>(bytes[1]) == 0xd8);
            CHECK((bytes.find("first metadata") != std::string::npos) == (path == first));
            CHECK((bytes.find("second metadata") != std::string::npos) == (path == second));
        }
        draw();
        CHECK(called);
    }
    SUBCASE("ImGui retries an interrupted atlas, vertex or index upload before reusing the HUD") {
        auto layer = std::make_unique<ui::ImGuiLayer>(window, vk);
        REQUIRE(vk.hud_cache_supported());
        const auto draw = [&](int fail_at) {
            REQUIRE(window.poll_events());
            layer->new_frame();
            layer->start_live_overlays(true);
            ImGui::GetBackgroundDrawList()->AddText({20, 20}, IM_COL32_WHITE, "Upload test");
            const auto frame = vk.begin_frame_commands();
            REQUIRE(frame);
            vk.begin_scene(*frame, glm::vec4(0.0f));
            if (fail_at) {
                FailUpload failure(fail_at);
                layer->render(*frame, true);
                CHECK(FailUpload::remaining == 0);
            } else {
                layer->render(*frame, true);
            }
            REQUIRE(vk.end_frame(*frame).submitted);
            CHECK(vk.hud_cache_valid() == (fail_at == 0));
            CHECK_FALSE(vk.device_lost());
        };
        draw(1); // new font atlas
        draw(0);
        draw(1); // vertex buffer
        draw(0);
        draw(2); // index buffer
        draw(0);
        layer.reset();
        CHECK(ui::ui_font(1) == nullptr);
        CHECK(ui::chat_font(0) == nullptr);
        CHECK(ui::plate_font() == nullptr);
    }
    SUBCASE("Changing zones reuses the pipelines and forgets the old casters and textures") {
        SUBCASE("Opaque materials with a single colour attachment") {
            REQUIRE_FALSE(vk.scene_motion());
        }
        SUBCASE("Cutouts with temporal rendering, both motion keys and all point shadow faces") {
            options.upscaler = render::Upscaler::Taa;
            options.light_shadows = 8;
            options.light_shadow_size = 128;
            vk.set_scene_options(options, shaders);
            CHECK(vk.scene_motion() == vk.caps().independent_blend);
            REQUIRE(vk.point_shadow_slots() == 8);
        }
        GameDir game(data.path());
        core::WorkerPool workers(2);
        struct RestoreWorkers {
            core::WorkerPool* previous = core::workers();
            ~RestoreWorkers() { core::set_workers(previous); }
        } restore_workers;
        std::unique_ptr<app::WorldObjects> objects;
        {
            // Make a rebuild on either unload or load fail even if the driver has a warm pipeline cache.
            test::ScratchDir startup("object_shaders");
            for (const char* name : {"object.vert.spv", "object.frag.spv", "motion_object.vert.spv",
                                     "motion_object.frag.spv", "object_shadow.vert.spv",
                                     "object_shadow.frag.spv", "object_point_shadow.vert.spv", "object_point_shadow.frag.spv"})
                std::filesystem::copy_file(shaders / name, startup.path() / name);
            objects = std::make_unique<app::WorldObjects>(vk, game, startup.path());
        }

        assets::Mesh mesh;
        mesh.vertices = {{{-0.5f, -0.5f, 0.5f}}, {{0.5f, -0.5f, 0.5f}}, {{0.0f, 0.5f, 0.5f}}};
        mesh.indices = {0, 1, 2};
        mesh.parts.push_back({0, 3, 0});
        mesh.materials.emplace_back().frames = {"door.png"};
        if (options.light_shadows) mesh.materials.front().blend = assets::BlendMode::Masked;
        render::SceneLighting lighting;
        lighting.shadow_view_proj[0] = glm::mat4(1.0f);
        assets::Zone zone;
        zone.terrain.push_back(mesh);
        zone.lights.push_back({{0, 0, 2}, {1, 1, 1}, 5});
        render::ZoneRenderer lamps(vk, zone, shaders);
        const auto empty_grid = vk.lamp_grid({});
        REQUIRE(empty_grid != VK_NULL_HANDLE);
        std::array<VkDescriptorSet, render::VkContext::kFramesInFlight> grids{};
        for (int pass = 0; pass < 3; ++pass) {
            core::set_workers(pass ? &workers : nullptr);
            zone.name = "test" + std::to_string(pass);
            objects->set_zone(&zone, nullptr);
            auto* renderer = objects->renderer();
            if (pass == 1) {
                lighting.params.x = 1.0f;
                lighting.vision.w = 1.0f;
                lighting.carried.z = render::kLampLightDistance;
                zone.lights.front().radius = 10;
                lamps.refresh_light_grid(zone);
            }
            renderer->set_lighting(lighting);
            int reads = 0;
            const auto read = [&](std::string_view name) -> std::optional<std::vector<std::byte>> {
                if (name == "error.png") throw std::runtime_error("archive read failed");
                if (name != "door.png") return std::nullopt;
                ++reads;
                const std::array pixel{std::byte{0xff}, static_cast<std::byte>(pass), std::byte{0}, std::byte{0xff}};
                const auto png = encode_png_rgba(pixel, 1, 1);
                const auto bytes = std::as_bytes(std::span(png));
                return std::vector<std::byte>(bytes.begin(), bytes.end());
            };
            if (pass == 1) {
                auto broken = mesh;
                broken.materials.front().frames.push_back("error.png");
                CHECK_THROWS_AS(renderer->add_model(std::move(broken), read), std::runtime_error);
                CHECK(renderer->model_count() == 0);
                CHECK(reads == 1);
                reads = 0;
            }
            if (pass == 2) {
                // A previous job fails while a new one makes room. Preserve the four published handles,
                // allow a retry of the texture, and abandon the pending work safely on a zone change.
                for (int i = 0; i < 4; ++i) REQUIRE(renderer->add_model(mesh, read) == i);
                {
                    FailObjectView failure;
                    CHECK_THROWS_AS(renderer->add_model(mesh, read), std::runtime_error);
                }
                REQUIRE(renderer->model_count() == 4);
                REQUIRE(renderer->add_model(mesh, read) == 4);
                CHECK(reads == 2);
                renderer->clear_models();
                reads = 0;
            }
            // Cross the queue limit, sharing a single source across jobs. The last model's input is gone
            // before prepare, but it must be ready to cast and draw on the very first frame.
            for (int i = 0; i < 6; ++i) {
                auto temporary = mesh;
                REQUIRE(renderer->add_model(std::move(temporary), read) == i);
            }
            CHECK(reads == 1);
            using Object = render::ObjectRenderer;
            std::array instances{Object::Instance{5}, Object::Instance{5}};
            instances[0].motion_key = Object::make_motion_key(5, 42);
            instances[1].motion_key = Object::make_motion_key(7, 42);
            CHECK(instances[0].motion_key != instances[1].motion_key);
            for (unsigned i = 0; i < render::VkContext::kFramesInFlight; ++i) {
                REQUIRE(window.poll_events());
                auto frame = vk.begin_frame_commands();
                REQUIRE(frame);
                CHECK(vk.lamp_grid(*frame) == empty_grid);
                if (pass < 2) {
                    lamps.share_light_grid(*frame);
                    auto& set = grids[frame->frame_slot];
                    if (pass == 0) set = vk.lamp_grid(*frame);
                    CHECK(set == vk.lamp_grid(*frame));
                    CHECK(set != empty_grid);
                    CHECK(set != VK_NULL_HANDLE);
                }
                if (pass == 1 && i == 0) {
                    FailObjectSubmit failure;
                    CHECK_THROWS_AS(renderer->prepare(*frame, instances), std::runtime_error);
                    CHECK_FALSE(renderer->any_in_reach(glm::vec3(0.0f), 5.0f));
                }
                renderer->prepare(*frame, instances);
                CHECK(renderer->any_in_reach(glm::vec3(0.0f), 5.0f));
                if (options.light_shadows) {
                    const auto last = render::point_shadow_cubes(vk.point_shadow_slots()) - 1;
                    for (std::uint32_t face = 0; face < render::kPointShadowFaces; ++face) {
                        vk.begin_point_shadow(*frame, last, face, true);
                        renderer->draw_point_shadow(*frame, glm::vec3(0.0f), 5.0f, face);
                        vk.end_point_shadow(*frame);
                    }
                }
                vk.begin_shadow_cascade(*frame, 0);
                renderer->draw_shadow(*frame, 0);
                vk.end_shadow_cascade(*frame);
                vk.begin_scene(*frame, glm::vec4(0.0f));
                renderer->draw_prepared(*frame, glm::mat4(1.0f), glm::vec3(0.0f), {});
                REQUIRE(vk.end_frame(*frame).submitted);
            }
            auto abandoned = mesh;
            abandoned.materials.front().frames = {"other.png"};
            REQUIRE(renderer->add_model(std::move(abandoned), read) == 6);
            objects->set_zone(nullptr, nullptr); // joins outstanding work without drawing it
            CHECK(objects->renderer()->model_count() == 0);
            CHECK_FALSE(objects->renderer()->any_in_reach(glm::vec3(0.0f), 5.0f));
            REQUIRE_FALSE(vk.device_lost());
        }
    }
    SUBCASE("Skies reuse cloud noise and compatible pipelines, recovering from partial construction") {
        assets::Sky sky;
        sky.index = 1;
        auto& mesh = sky.dome.emplace().mesh;
        mesh.vertices = {{{-0.5f, -0.5f, 0.5f}}, {{0.5f, -0.5f, 0.5f}}, {{0.0f, 0.5f, 0.5f}}};
        mesh.indices = {0, 1, 2};
        mesh.parts.push_back({0, 3, 0});
        mesh.materials.emplace_back();

        render::SkyRenderer::Cache cache;
        render::TargetRingRenderer markers(vk, shaders);
        render::TargetRingBatch batch;
        for (std::size_t i = 0; i < batch.kCapacity; ++i) {
            render::TargetRing ring;
            ring.radius = 1.0f + static_cast<float>(i);
            batch.add(ring);
        }
        const auto draw = [&](const std::filesystem::path& path, bool expect_clouds) {
            render::SkyRenderer renderer(vk, sky, path, nullptr, {}, &cache);
            render::SkyFrame state;
            state.atmosphere = state.volumetric_clouds = true;
            const glm::mat4 identity(1.0f);
            for (unsigned i = 0; i < render::VkContext::kFramesInFlight; ++i) {
                REQUIRE(window.poll_events());
                const auto frame = vk.begin_frame_commands();
                REQUIRE(frame);
                renderer.prepare(*frame, identity, identity, state);
                CHECK(renderer.volumetric_ready() == expect_clouds);
                vk.begin_scene(*frame, glm::vec4(0.0f));
                renderer.draw(*frame, identity, identity, state);
                vk.begin_translucent(*frame, false);
                markers.draw(*frame, {}, batch);
                REQUIRE(vk.end_frame(*frame).submitted);
                CHECK_FALSE(vk.device_lost());
            }
        };
        std::filesystem::path directory;
        {
            test::ScratchDir temporary("sky_shaders");
            directory = temporary.path();
            for (const char* name : {"sky.vert.spv", "sky.frag.spv", "atmosphere.vert.spv", "clouds.comp.spv"})
                std::filesystem::copy_file(shaders / name, directory / name);
            // The last stage fails. No half-initialised cache should reach the next attempt.
            CHECK_THROWS_AS(render::SkyRenderer(vk, sky, directory, nullptr, {}, &cache), std::runtime_error);
            CHECK_FALSE(cache);
            std::filesystem::copy_file(shaders / "atmosphere.frag.spv", directory / "atmosphere.frag.spv");
            draw(directory, false); // noise shader missing, fall back to the painted sky
            std::filesystem::copy_file(shaders / "cloud_noise.comp.spv", directory / "cloud_noise.comp.spv");
            draw(directory, true);
        }
        // Neither the sky pipelines nor the cloud generator can be rebuilt from the removed shader directory.
        sky.index = 2;
        draw(directory, true);
    }
    SUBCASE("Housing props follow spawn ownership and only scenery changes the visual floor") {
        GameDir game_dir(data.path());
        auto offline = std::make_unique<net::GameConnection>(game_dir);
        assets::Zone zone;
        zone.name = "housing";
        auto& mesh = zone.objects["TABLE_ACTORDEF"];
        mesh.vertices = {{{-2, -2, 0}}, {{0, 2, 0}}, {{2, -2, 0}}};
        mesh.indices = {0, 1, 2};
        mesh.parts.push_back({0, 3, 0});
        mesh.materials.emplace_back().frames = {"table.png"};
        app::WorldObjects world(vk, game_dir, shaders);
        world.set_zone(&zone, nullptr);
        auto& estate = const_cast<game::RealEstateManager&>(offline->real_estate());
        net::RePlacedItem item;
        item.re = 1;
        item.item_id = 2;
        item.tag = "TABLE";
        const auto update = [&] { world.update(*offline, nullptr); };
        const glm::vec3 above{0, 0, 2};
        const auto check_owner = [&](bool npc) {
            const auto visual = world.visual_generation(), floor = world.floor_generation();
            item.npc_item = npc; // same key, tag and pose
            estate.add_placed(item);
            update();
            CHECK(world.placed_bounds(1, 2).has_value() == !npc);
            CHECK(world.take_flora_changes().size() == 1);
            CHECK(world.visual_surface_below(above).has_value() == !npc);
            CHECK(world.floor_below(above, 0).has_value() == !npc);
            std::vector<game::PickActor> actors;
            std::vector<app::WorldObjects::PickRef> refs;
            world.pick_actors(actors, refs, false);
            CHECK(refs.empty() == npc);
            CHECK(world.visual_generation() != visual);
            CHECK(world.floor_generation() != floor);
        };
        check_owner(false);
        check_owner(true);
        check_owner(false);
        world.set_zone(&zone, nullptr);
        item.npc_item = true;
        estate.add_placed(item);
        const auto empty_visual = world.visual_generation();
        update();
        CHECK_FALSE(world.placed_bounds(1, 2));
        CHECK(world.take_flora_changes().empty());
        CHECK(world.visual_generation() == empty_visual);
        check_owner(false);

        // A preview moves, but the placed surface at the server's position hasn't changed.
        const auto visual = world.visual_generation(), floor = world.floor_generation();
        auto& placement = const_cast<game::Placement&>(offline->placement());
        net::RePlaceReply session;
        session.item = item;
        placement.begin(session);
        auto& drops = const_cast<std::vector<game::GroundObject>&>(offline->ground_objects());
        auto& coins = const_cast<std::unordered_map<std::uint32_t, game::GroundObject>&>(offline->loose_coins());
        drops.emplace_back().name = item.tag;
        coins[1].name = item.tag;
        for (float x : {4.0f, 8.0f}) {
            placement.move_to({x, 0, 0});
            drops[0].position.x = coins[1].position.x = x;
            update();
            REQUIRE(world.ghost_bounds());
            CHECK(world.ghost_bounds()->center.x == x);
            CHECK(world.visual_surface_below(above));
            CHECK_FALSE(world.visual_surface_below({x, 0, 2}));
            CHECK(world.visual_generation() == visual);
            CHECK(world.floor_generation() == floor);
        }
        drops.clear();
        coins.clear();
        placement.stop();
        update();
        CHECK(world.visual_generation() == visual);
        CHECK(world.floor_generation() == floor);

        // Passable scenery still contributes. Its movement invalidates effects but leaves collision alone.
        item.no_collision = true;
        estate.add_placed(item);
        update();
        CHECK(world.visual_generation() == visual);
        CHECK(world.floor_generation() != floor);
        const auto passable_floor = world.floor_generation();
        item.server_pos.x = 8;
        estate.add_placed(item);
        update();
        CHECK(world.visual_generation() != visual);
        CHECK(world.floor_generation() == passable_floor);
        CHECK_FALSE(world.visual_surface_below(above));
        CHECK(world.visual_surface_below({8, 0, 2}));

        auto& scenery = const_cast<std::vector<game::NamedSceneObject>&>(offline->named_scene_objects());
        const auto before_scenery = world.visual_generation();
        scenery.emplace_back().actor.name = item.tag;
        update();
        CHECK(world.visual_surface_below(above));
        CHECK(world.visual_generation() != before_scenery);
        const auto with_scenery = world.visual_generation();
        scenery.clear();
        update();
        CHECK_FALSE(world.visual_surface_below(above));
        CHECK(world.visual_generation() != with_scenery);
    }
    SUBCASE("Simulating device loss skips the driver fault query") {
        vk.simulate_device_lost();
        CHECK_FALSE(vk.begin_frame_commands());
        CHECK(vk.device_lost());
        CHECK(vk.device_lost_reason() == "simulated by /debug_gpulost");
    }
}
