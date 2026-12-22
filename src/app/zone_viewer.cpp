#include <algorithm>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

#include "app/frame_bench.h"
#include "app/frame_pace.h"
#include "app/light_tweaks.h"
#include "app/terrain_cache.h"
#include "app/viewer_crowd.h"
#include "app/viewer_weather.h"
#include "app/spell_bolts.h"
#include "app/ui_demo.h"
#include "app/zone_particles.h"
#include "render/ambient_probe.h"
#include "app/spell_particles.h"
#include "game/spells.h"
#include "assets/ground_refine.h"
#include "assets/mesh_tangents.h"
#include "assets/sky.h"
#include "assets/texture_overrides.h"
#include "assets/zone_flora.h"
#include "assets/zone.h"
#include "audio/audio_system.h"
#include "core/ascii_case.h"
#include "core/path_utf8.h"
#include "core/config.h"
#include "core/extensions.h"
#include "core/game_dir.h"
#include "core/log.h"
#include "game/scene_fog.h"
#include "game/light_list.h"
#include "game/option_commands.h"
#include "game/scene_light.h"
#include "render/ambient_probe.h"
#include "render/cover_map.h"
#include "render/scene_lighting.h"
#include "render/ambient_probe.h"
#include "game/view_distance.h"
#include "core/old_ui_settings.h"
#include "app/window_icon.h"
#include "platform/paths.h"
#include "platform/window.h"
#include "game/sky_clock.h"
#include "render/camera.h"
#include "core/file_writer.h"
#include "core/png_write.h"
#include "render/renderer_choice.h"
#include "render/atmosphere.h"
#include "render/horizon.h"
#include "game/collision.h"
#include "game/zone_names.h"
#include "game/sky_colours.h"
#include "game/particles.h"
#include "assets/spell_effects.h"
#include "core/ini_file.h"
#include "ui/imgui_layer.h"
#include "ui/item_windows.h"
#include "ui/ui_textures.h"
#include "app/zone_viewer_internal.h"

namespace hailstone::app::viewer {

// mouse/keys are false while the UI has the mouse or keyboard focus.
void update_camera(hailstone::render::FlyCamera& cam, hailstone::platform::Window& window, float dt, bool mouse,
                   bool keys) {
    using hailstone::platform::Key;
    const auto& in = window.input();
    bool look = mouse && in.right_button;
    window.set_mouse_captured(look);
    if (look) cam.rotate(-in.mouse_dx * 0.0025f, -in.mouse_dy * 0.0025f);
    if (!keys) return;

    float speed = in.is_down(Key::LeftShift) ? 400.0f : 100.0f; // EQ units per second
    glm::vec3 move(0.0f);
    if (in.is_down(Key::W)) move += cam.forward();
    if (in.is_down(Key::S)) move -= cam.forward();
    if (in.is_down(Key::D)) move += cam.right();
    if (in.is_down(Key::A)) move -= cam.right();
    if (in.is_down(Key::Space)) move.z += 1.0f;
    if (in.is_down(Key::LeftCtrl)) move.z -= 1.0f;
    if (glm::dot(move, move) > 0.0f) cam.position += glm::normalize(move) * speed * dt;
}

// Use the client's carried-light order and default stacking for every viewer.
hailstone::render::SceneLighting viewer_lighting(const hailstone::assets::Zone& zone, const CrowdScene* crowd,
                                                const hailstone::game::SceneLight& scene, const glm::vec3& eye,
                                                const std::vector<hailstone::game::LightSource>& glows,
                                                const hailstone::render::Daylight& sky, std::size_t budget) {
    using namespace hailstone;
    auto lights = game::select_lights(zone.lights, glows, eye, render::kLampLightDistance, budget);
    const auto held = crowd && !crowd->carried.empty()
        ? app::put_carried_first(lights, crowd->carried, glows.size(), eye, render::kLampLightDistance, budget) : 0;
    const float stacking = static_cast<float>(app::LightTweaks{}.carried_light_stacking) / 100.0f;
    return render::make_scene_lighting(scene, lights, held + glows.size(), render::LightingMode::Modern,
                                       sky, held, stacking);
}

void position_camera(hailstone::render::FlyCamera& camera, const hailstone::assets::Zone& zone, const Options& opts) {
    using namespace hailstone;
    camera.position = opts.position.value_or((zone.bounds_min + zone.bounds_max) * 0.5f);
    if (opts.stand && opts.position) {
        // As a player stands there: eye height over the floor (the comparison surveys).
        const auto collision = game::CollisionMesh::build(zone);
        // A ceiling's underside can be the highest collision plane below the survey point.
        if (auto floor = collision.ground_below(camera.position)) camera.position.z = *floor + 6.0f;
        else log::warn("--stand: no floor under ({:.0f} {:.0f})", camera.position.x, camera.position.y);
    }
}

// The same zone, camera, materials, characters and UI drive all modules.
hailstone::game::ZoneFogInput viewer_fog_input(const Options& opts) {
    using namespace hailstone;
    game::ZoneFogInput viewer_fog = opts.zone_fog.value_or(game::ZoneFogInput{});
    if (opts.fog) {
        viewer_fog.fog_minclip = opts.fog->x;
        viewer_fog.fog_maxclip = opts.fog->y;
    }
    viewer_fog.time_type = static_cast<std::uint8_t>(opts.time_type >= 0 ? opts.time_type : (opts.sky > 0 ? 1 : 0));
    return viewer_fog;
}

hailstone::game::SkyClock viewer_clock(const Options& opts) {
    hailstone::game::SkyClock sky_clock;
    float h = opts.time_hour <= 0.0f ? opts.time_hour + 24.0f : opts.time_hour;
    int hour = static_cast<int>(h);
    sky_clock.set(hour, static_cast<int>((h - static_cast<float>(hour)) * 60.0f), 0.0);
    return sky_clock;
}

hailstone::game::SceneFogFrame viewer_environment(hailstone::game::SceneFog& scene_fog, float sky_hour,
        const Options& opts, const std::optional<hailstone::assets::Zone>& zone,
        const hailstone::render::FlyCamera& camera, std::uint8_t& camera_region) {
    using namespace hailstone;
    game::SceneFogInput in;
    float h = std::fmod(sky_hour, 24.0f);
    if (h < 0.0f) h += 24.0f;
    int hour = static_cast<int>(std::floor(h));
    in.minute = std::clamp(static_cast<int>((h - static_cast<float>(hour)) * 60.0f), 0, 59);
    in.hour = hour < 1 ? hour + 24 : hour;
    // The region type at the camera (outside the world the last one stays).
    if (zone && !zone->regions.empty() && zone->regions.in_world(camera.position))
        camera_region = static_cast<std::uint8_t>(zone->regions.lookup(camera.position).flags & 0xff);
    in.camera_region = camera_region;
    in.clip_plane = opts.clip_plane; // no player actor: light level 1
    in.infravision_innate = opts.vision == 1;
    in.ultravision_innate = opts.vision == 2;
    return scene_fog.frame(in);
}

hailstone::game::SceneLight viewer_light(const hailstone::game::ZoneFogInput& viewer_fog, float sky_hour,
        const hailstone::assets::Zone& zone, const hailstone::game::SceneFogFrame& fog_frame) {
    using namespace hailstone;
    game::SceneLightInput light;
    light.time_type = viewer_fog.time_type;
    light.hour = sky_hour;
    light.global_ambient = zone.global_ambient;
    light.player_light = fog_frame.light_level;
    light.ambient_colour = fog_frame.ambient;
    light.special_colour = fog_frame.special_ambient;
    light.vision_lift = fog_frame.vision_lift;
    return game::compute_scene_light(light);
}

int run_zone(Options& opts, render::RendererChoice& choice) {
    std::optional<assets::Zone> zone;
    if (!opts.zone.empty()) {
        if (opts.game_dir.empty()) throw std::runtime_error("--zone needs --game-dir or EQ_GAME_DIR");
        GameDir game = open_game_dir(opts.game_dir, opts.classic_dir);
        auto t0 = std::chrono::steady_clock::now();
        zone = assets::load_zone(game, opts.zone);
        if (!opts.no_smooth_ground) {
            const auto r = assets::refine_ground(*zone);
            log::info("smoothed ground: {} triangles drawn as {}, {} curved edges, at most {:.2f} units off",
                      r.ground_triangles, r.triangles, r.curved_edges, r.max_offset);
        }
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
        log::info("loaded {}: {} terrain meshes, {} objects, {} placements, {} lights in {} ms; bounds {:.0f} {:.0f} "
                  "{:.0f} to {:.0f} {:.0f} {:.0f}",
                  zone->name, zone->terrain.size(), zone->objects.size(), zone->placements.size(),
                  zone->lights.size(), ms.count(), zone->bounds_min.x, zone->bounds_min.y, zone->bounds_min.z,
                  zone->bounds_max.x, zone->bounds_max.y, zone->bounds_max.z);
    }

    platform::WindowDesc window_desc;
    if (opts.window_size_given) { // the UI demo, or a zone viewer run measured at a size (--bench, --gpu-timing)
        window_desc.width = opts.window_width;
        window_desc.height = opts.window_height;
    }
    if (!opts.tonemap_given) opts.scene.tonemap = render::automatic_tonemap(lighting_mode(opts));
    opts.scene.modern_lighting = opts.modern;
    return run_scene_viewer(choice.scene(), opts, zone, window_desc);
}

} // namespace hailstone::app::viewer
