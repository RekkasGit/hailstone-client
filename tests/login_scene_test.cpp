// The login screen's scene preparation, gate and camera (app/login_scene.h, game/login_scene_camera.h): every gate
// transition, the camera fitting boxes from gnome to ogre in the script's free areas, and preparing the real
// character archives on its thread.
#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include <glm/glm.hpp>

#include "app/login_scene.h"
#include "app/login_scene_reach.h"
#include "assets/character.h"
#include "game/appearance.h"
#include "core/game_dir.h"
#include "game/login_scene_camera.h"
#include "game/spawn_heights.h"
#include "game/view_distance.h"
#include "render/actor_draw.h"
#include "render/camera.h"
#include "game_files.h"
#include "scratch_dir.h"

using namespace hailstone;

namespace {

constexpr auto kPatience = std::chrono::seconds(30);
constexpr double kPrepareDelay = 0.25;

bool wait_prep_ready(const app::LoginScenePrep& prep) {
    const auto until = std::chrono::steady_clock::now() + kPatience;
    while (!prep.ready()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

bool start_prep_soon(app::LoginScenePrep& prep, const GameDir& game, bool read_characters, bool luclin,
                     std::uint32_t race, std::uint8_t gender, std::string_view zone = "clz") {
    const auto until = std::chrono::steady_clock::now() + kPatience;
    while (!prep.start(game, read_characters, luclin, race, gender, zone)) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

app::LoginSceneWish full_wish() {
    app::LoginSceneWish w;
    w.on = true;
    w.idle = true;
    w.base_files = true;
    w.has_look = true;
    w.area = true;
    w.picked = true;
    w.server = "server";
    w.scene = "scene";
    return w;
}

void prepare_gate(app::LoginSceneGate& gate, const app::LoginSceneWish& wish, double start) {
    REQUIRE(gate.step(wish, false, start) == app::LoginSceneStep::None);
    REQUIRE(gate.step(wish, false, start + 0.24) == app::LoginSceneStep::None);
    REQUIRE(gate.step(wish, false, start + kPrepareDelay) == app::LoginSceneStep::Prepare);
}

void load_gate(app::LoginSceneGate& gate, const app::LoginSceneWish& wish, double start) {
    prepare_gate(gate, wish, start);
    REQUIRE(gate.step(wish, true, start + kPrepareDelay) == app::LoginSceneStep::Load);
    gate.loaded(true);
    REQUIRE(gate.shown(wish));
}

struct View {
    int width, height;
    game::SceneArea area;
};

constexpr std::array<View, 4> kViews{{
    {1600, 900, {0.29625f, 0.09111f, 0.99f, 0.98222f}},
    {1024, 768, {0.462f, 0.107f, 0.984f, 0.979f}},
    {3440, 1440, {0.1378f, 0.0569f, 0.9954f, 0.9889f}},
    {700, 900, {0.30f, 0.107f, 0.98f, 0.979f}},
}};

game::LoginCameraInput camera_input(float width, float height, const View& view) {
    const float depth = width * 0.6f;
    const glm::vec3 center{3.0f, -2.0f, 1.0f};
    game::LoginCameraInput in;
    in.lo = {center.x - depth * 0.5f, center.y - width * 0.5f, center.z};
    in.hi = {center.x + depth * 0.5f, center.y + width * 0.5f, center.z + height};
    in.middle = center;
    in.area = view.area;
    in.width = view.width;
    in.height = view.height;
    in.min_distance = 1.0f;
    in.max_distance = 200.0f;
    return in;
}

void check_camera_fits(const game::LoginCameraInput& in, const game::LoginCamera& cam) {
    render::FlyCamera camera;
    camera.position = cam.position;
    camera.yaw = cam.yaw;
    camera.pitch = cam.pitch;
    camera.fov_units = cam.fov_units;
    const glm::mat4 vp = camera.projection(in.width, in.height, 100000.0f) * camera.view();
    const float margin_x = 0.05f * (in.area.x1 - in.area.x0);
    const float margin_y = 0.05f * (in.area.y1 - in.area.y0);
    const float eps = 2e-3f;
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 p{(i & 1) ? in.hi.x : in.lo.x, (i & 2) ? in.hi.y : in.lo.y, (i & 4) ? in.hi.z : in.lo.z};
        const glm::vec4 clip = vp * glm::vec4(p, 1.0f);
        REQUIRE(clip.w > 0.0f);
        const float sx = clip.x / clip.w * 0.5f + 0.5f;
        const float sy = 0.5f - clip.y / clip.w * 0.5f;
        CAPTURE(i);
        CAPTURE(sx);
        CAPTURE(sy);
        CAPTURE(cam.distance);
        CAPTURE(cam.fov_units);
        CHECK(sx >= in.area.x0 + margin_x - eps);
        CHECK(sx <= in.area.x1 - margin_x + eps);
        CHECK(sy >= in.area.y0 + margin_y - eps);
        CHECK(sy <= in.area.y1 - margin_y + eps);
    }
}

glm::vec2 screen_position(const game::LoginCameraInput& in, const game::LoginCamera& cam, const glm::vec3& p) {
    render::FlyCamera camera;
    camera.position = cam.position;
    camera.yaw = cam.yaw;
    camera.pitch = cam.pitch;
    camera.fov_units = cam.fov_units;
    const glm::mat4 vp = camera.projection(in.width, in.height, 100000.0f) * camera.view();
    const glm::vec4 clip = vp * glm::vec4(p, 1.0f);
    REQUIRE(clip.w > 0.0f);
    return {clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f};
}

// The leftmost screen x among the box's eight corners.
float left_edge(const game::LoginCameraInput& in, const game::LoginCamera& cam) {
    float out = 1.0f;
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 p{(i & 1) ? in.hi.x : in.lo.x, (i & 2) ? in.hi.y : in.lo.y, (i & 4) ? in.hi.z : in.lo.z};
        out = std::min(out, screen_position(in, cam, p).x);
    }
    return out;
}

std::string height_line(std::uint32_t race, float male, float female) {
    std::string line = std::to_string(race) + "^0";
    for (int i = 2; i <= 88; ++i) line += "^0";
    line += "^" + std::to_string(male) + "^" + std::to_string(female) + "\n";
    return line;
}

} // namespace

TEST_CASE("login scene camera: every box fits the free area in every window") {
    const std::array<float, 3> widths{2.0f, 4.0f, 7.0f}; // gnome to ogre
    const std::array<float, 3> heights{3.0f, 6.0f, 10.0f};
    for (const View& view : kViews) {
        for (float width : widths) {
            for (float height : heights) {
                CAPTURE(view.width);
                CAPTURE(view.height);
                CAPTURE(width);
                CAPTURE(height);
                const game::LoginCameraInput in = camera_input(width, height, view);
                const game::LoginCamera cam = game::login_scene_camera(in);
                CHECK(cam.yaw == doctest::Approx(std::numbers::pi_v<float>));
                CHECK(cam.pitch == doctest::Approx(-4.0f * std::numbers::pi_v<float> / 180.0f));
                CHECK(cam.fov_units == doctest::Approx(game::kStockFovUnits));
                CHECK(cam.distance >= in.min_distance - 1e-3f);
                CHECK(cam.distance <= in.max_distance + 1e-3f);
                check_camera_fits(in, cam);
            }
        }
    }
}

TEST_CASE("login scene camera: min_distance is respected when max_distance allows it") {
    const View& view = kViews[0];
    game::LoginCameraInput in = camera_input(2.0f, 3.0f, view);
    in.min_distance = 50.0f;
    in.max_distance = 100.0f;
    const game::LoginCamera cam = game::login_scene_camera(in);
    CHECK(cam.distance >= in.min_distance - 1e-3f);
    CHECK(cam.distance <= in.max_distance + 1e-3f);
    CHECK(cam.distance == doctest::Approx(in.min_distance));
    CHECK(cam.fov_units == doctest::Approx(game::kStockFovUnits));
    check_camera_fits(in, cam);
}

TEST_CASE("login scene camera: a tight max_distance grows the field of view, up to 160") {
    const View& view = kViews[0];
    game::LoginCameraInput in = camera_input(7.0f, 10.0f, view);
    in.min_distance = 1.0f;
    in.max_distance = 12.0f;
    const game::LoginCamera grown = game::login_scene_camera(in);
    CHECK(grown.distance == doctest::Approx(in.max_distance));
    CHECK(grown.fov_units > game::kStockFovUnits);
    CHECK(grown.fov_units < 160.0f);
    check_camera_fits(in, grown);

    in.max_distance = 2.0f; // too tight even for 160
    const game::LoginCamera capped = game::login_scene_camera(in);
    CHECK(capped.distance == doctest::Approx(in.max_distance));
    CHECK(capped.fov_units == doctest::Approx(160.0f));
}

TEST_CASE("login scene camera: the body middle stands on 50% unless the free area's edge holds it") {
    const game::SceneArea area{584.0f / 1600.0f, 0.09111f, 0.99f, 0.98222f};
    const float inner_left = area.x0 + 0.05f * (area.x1 - area.x0);
    const float depth = 0.6f;
    const auto side_box = [&](float width, float height) {
        game::LoginCameraInput in;
        in.lo = {-depth * 0.5f, -width * 0.5f, 0.0f};
        in.hi = {depth * 0.5f, width * 0.5f, height};
        in.middle = {0.0f, 0.0f, height * 0.5f};
        in.area = area;
        in.width = 1600;
        in.height = 900;
        in.min_distance = 1.0f;
        in.max_distance = 200.0f;
        return in;
    };

    // A narrow box (width 2, height 6): the middle stays on 50% and all of it is inside the margin.
    {
        const game::LoginCameraInput in = side_box(2.0f, 6.0f);
        const game::LoginCamera cam = game::login_scene_camera(in);
        CHECK(screen_position(in, cam, in.middle).x == doctest::Approx(0.5f).epsilon(0.002f));
        check_camera_fits(in, cam);
    }

    // The width at which the box's left edge, with the middle on 50%, just meets the inner left edge.
    const auto boundary_width = [&] {
        float lo = 0.1f, hi = 100.0f;
        for (int i = 0; i < 80; ++i) {
            const float mid = (lo + hi) * 0.5f;
            const game::LoginCameraInput in = side_box(mid, 6.0f);
            const game::LoginCamera cam = game::login_scene_camera(in);
            if (screen_position(in, cam, in.middle).x > 0.5f + 1e-6f) hi = mid;
            else lo = mid;
        }
        return lo;
    }();
    {
        const game::LoginCameraInput in = side_box(boundary_width * 0.99f, 6.0f);
        const game::LoginCamera cam = game::login_scene_camera(in);
        CHECK(screen_position(in, cam, in.middle).x == doctest::Approx(0.5f).epsilon(0.002f));
        check_camera_fits(in, cam);
    }
    {
        const game::LoginCameraInput in = side_box(boundary_width * 1.05f, 6.0f);
        const game::LoginCamera cam = game::login_scene_camera(in);
        CHECK(screen_position(in, cam, in.middle).x > 0.5f + 1e-3f);
        CHECK(left_edge(in, cam) == doctest::Approx(inner_left).epsilon(0.002f));
        check_camera_fits(in, cam);
    }

    // A skewed box (a weapon on one side): only the side that reaches the card holds the middle back.
    {
        game::LoginCameraInput in = side_box(1.0f, 6.0f);
        in.lo.y = -4.0f; // the weapon reaches left, toward the card
        in.hi.y = 1.0f;
        const game::LoginCamera cam = game::login_scene_camera(in);
        CHECK(screen_position(in, cam, in.middle).x > 0.5f + 2e-3f);
        CHECK(left_edge(in, cam) == doctest::Approx(inner_left).epsilon(0.002f));
        check_camera_fits(in, cam);
    }
    {
        game::LoginCameraInput in = side_box(1.0f, 6.0f);
        in.lo.y = -1.0f;
        in.hi.y = 4.0f; // the weapon reaches right, away from the card
        const game::LoginCamera cam = game::login_scene_camera(in);
        CHECK(screen_position(in, cam, in.middle).x == doctest::Approx(0.5f).epsilon(0.002f));
        CHECK(left_edge(in, cam) > inner_left + 0.01f);
        check_camera_fits(in, cam);
    }

    // 1024x768 with the card left: the box always fits and the middle stands at 50% or further right.
    {
        const game::SceneArea small{474.0f / 1024.0f, kViews[1].area.y0, kViews[1].area.x1, kViews[1].area.y1};
        for (float width : {2.0f, 4.0f, 7.0f}) {
            for (float height : {3.0f, 6.0f, 10.0f}) {
                CAPTURE(width);
                CAPTURE(height);
                game::LoginCameraInput in;
                in.lo = {-depth * 0.5f, -width * 0.5f, 0.0f};
                in.hi = {depth * 0.5f, width * 0.5f, height};
                in.middle = {0.0f, 0.0f, height * 0.5f};
                in.area = small;
                in.width = 1024;
                in.height = 768;
                in.min_distance = 1.0f;
                in.max_distance = 200.0f;
                const game::LoginCamera cam = game::login_scene_camera(in);
                check_camera_fits(in, cam);
                CHECK(screen_position(in, cam, in.middle).x >= 0.5f - 2e-3f);
            }
        }
    }
}

TEST_CASE("login scene gate: the option must stay wanted for 0.25 s on one server") {
    const auto wish = full_wish();
    app::LoginSceneGate gate;
    CHECK(gate.step(wish, true, 10.0) == app::LoginSceneStep::None);
    CHECK(gate.step(wish, true, 10.24) == app::LoginSceneStep::None);
    CHECK(gate.step(wish, true, 10.25) == app::LoginSceneStep::Prepare);

    // An interruption resets the wait.
    app::LoginSceneGate interrupted;
    auto lacking = wish;
    lacking.has_look = false;
    CHECK(interrupted.step(wish, true, 10.0) == app::LoginSceneStep::None);
    CHECK(interrupted.step(lacking, true, 10.24) == app::LoginSceneStep::None);
    CHECK(interrupted.step(wish, true, 10.25) == app::LoginSceneStep::None);
    CHECK(interrupted.step(wish, true, 10.49) == app::LoginSceneStep::None);
    CHECK(interrupted.step(wish, true, 10.50) == app::LoginSceneStep::Prepare);

    // Another server starts the wait again.
    app::LoginSceneGate other_server;
    auto other = wish;
    other.server = "other";
    CHECK(other_server.step(wish, true, 10.0) == app::LoginSceneStep::None);
    CHECK(other_server.step(other, true, 10.24) == app::LoginSceneStep::None);
    CHECK(other_server.step(other, true, 10.25) == app::LoginSceneStep::None);
    CHECK(other_server.step(other, true, 10.49) == app::LoginSceneStep::Prepare);

    // Each condition of want is required; picked is only for the note.
    const auto blocked = [&](auto change) {
        app::LoginSceneGate g;
        auto w = wish;
        change(w);
        CHECK(g.step(w, true, 10.0) == app::LoginSceneStep::None);
        CHECK(g.step(w, true, 11.0) == app::LoginSceneStep::None);
    };
    blocked([](auto& w) { w.on = false; });
    blocked([](auto& w) { w.idle = false; });
    blocked([](auto& w) { w.base_files = false; });
    blocked([](auto& w) { w.has_look = false; });
    blocked([](auto& w) { w.area = false; });
    app::LoginSceneGate unpicked;
    auto no_pick = wish;
    no_pick.picked = false;
    CHECK(unpicked.step(no_pick, true, 10.0) == app::LoginSceneStep::None);
    CHECK(unpicked.step(no_pick, true, 10.25) == app::LoginSceneStep::Prepare);
}

TEST_CASE("login scene gate: another scene drops, waits and prepares like another server") {
    auto wish = full_wish();
    wish.scene = "";
    app::LoginSceneGate gate;
    load_gate(gate, wish, 10.0);
    auto other = wish;
    other.scene = "original";
    CHECK(gate.step(other, false, 12.0) == app::LoginSceneStep::Drop);
    CHECK_FALSE(gate.shown(other));
    CHECK(gate.step(other, false, 12.0) == app::LoginSceneStep::None);
    CHECK(gate.step(other, false, 12.24) == app::LoginSceneStep::None);
    CHECK(gate.step(other, false, 12.25) == app::LoginSceneStep::Prepare);
}

TEST_CASE("login scene gate: a failed scene is remembered per (server, scene)") {
    auto a = full_wish();
    a.scene = "a";
    app::LoginSceneGate gate;
    prepare_gate(gate, a, 10.0);
    REQUIRE(gate.step(a, true, 11.0) == app::LoginSceneStep::Load);
    gate.loaded(false);
    // The same pair without anything else in between stays failed.
    CHECK(gate.step(a, true, 12.0) == app::LoginSceneStep::None);
    CHECK(gate.step(a, true, 13.0) == app::LoginSceneStep::None);
    // Another scene of the same server may be prepared.
    auto b = a;
    b.scene = "b";
    CHECK(gate.step(b, true, 14.0) == app::LoginSceneStep::None);
    CHECK(gate.step(b, true, 14.25) == app::LoginSceneStep::Prepare);
    // And another server's scene as well.
    app::LoginSceneGate moved;
    prepare_gate(moved, a, 10.0);
    REQUIRE(moved.step(a, true, 11.0) == app::LoginSceneStep::Load);
    moved.loaded(false);
    auto other = a;
    other.scene = "b";
    CHECK(moved.step(other, true, 12.0) == app::LoginSceneStep::None);
    CHECK(moved.step(other, true, 12.25) == app::LoginSceneStep::Prepare);
    auto other_server = a;
    other_server.server = "other";
    CHECK(moved.step(other_server, true, 13.0) == app::LoginSceneStep::Drop);
    CHECK(moved.step(other_server, true, 14.0) == app::LoginSceneStep::None);
    CHECK(moved.step(other_server, true, 14.25) == app::LoginSceneStep::Prepare);
}

TEST_CASE("login scene gate: side is the login card on the left") {
    const auto wish = full_wish();
    app::LoginSceneGate gate;
    CHECK(gate.side(wish));
    auto w = wish;
    w.on = false;
    CHECK_FALSE(gate.side(w));
    w = wish;
    w.picked = false;
    CHECK_FALSE(gate.side(w));
    w = wish;
    w.setup = true;
    CHECK_FALSE(gate.side(w));
    w = wish;
    w.base_files = false;
    CHECK_FALSE(gate.side(w));
    w = wish;
    w.has_look = false; // the note stays on the left
    CHECK(gate.side(w));
    w = wish;
    w.idle = false; // busy keeps the card where it was
    CHECK(gate.side(w));
    // During preparing and loading the card is still at the left.
    prepare_gate(gate, wish, 10.0);
    CHECK(gate.side(wish));
    REQUIRE(gate.step(wish, true, 10.25) == app::LoginSceneStep::Load);
    CHECK(gate.side(wish));
    gate.loaded(false);
    CHECK_FALSE(gate.side(wish));
    auto other_scene = wish;
    other_scene.scene = "other";
    CHECK(gate.side(other_scene));
    auto other_server = wish;
    other_server.server = "other";
    CHECK(gate.side(other_server));
    app::LoginSceneGate loaded;
    load_gate(loaded, wish, 10.0);
    CHECK(loaded.side(wish));
}

TEST_CASE("login scene gate: preparing drops when unwanted and loads when ready and wanted") {
    const auto wish = full_wish();
    const auto drops = [&](auto change) {
        app::LoginSceneGate gate;
        prepare_gate(gate, wish, 10.0);
        auto changed = wish;
        change(changed);
        CHECK(gate.step(changed, true, 11.0) == app::LoginSceneStep::Drop);
        CHECK_FALSE(gate.shown(changed));
        // Back in Off, the wait begins again.
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
    };
    drops([](auto& w) { w.on = false; });
    drops([](auto& w) { w.idle = false; });
    drops([](auto& w) { w.server = "other"; });

    app::LoginSceneGate gate;
    prepare_gate(gate, wish, 10.0);
    CHECK_FALSE(gate.shown(wish));
    CHECK(gate.step(wish, false, 11.0) == app::LoginSceneStep::None); // not ready yet
    auto no_look = wish;
    no_look.has_look = false;
    CHECK(gate.step(no_look, true, 11.0) == app::LoginSceneStep::None); // stays preparing
    auto no_area = wish;
    no_area.area = false;
    CHECK(gate.step(no_area, true, 11.0) == app::LoginSceneStep::None); // stays preparing
    CHECK(gate.step(wish, true, 11.0) == app::LoginSceneStep::Load);
    CHECK(gate.step(wish, true, 11.0) == app::LoginSceneStep::None); // already loading
    gate.loaded(true);
    CHECK(gate.shown(wish));
}

TEST_CASE("login scene gate: a loaded scene drops when unwanted, and shown follows look and area") {
    const auto wish = full_wish();
    const auto drops = [&](auto change) {
        app::LoginSceneGate gate;
        load_gate(gate, wish, 10.0);
        auto changed = wish;
        change(changed);
        CHECK(gate.step(changed, false, 12.0) == app::LoginSceneStep::Drop);
        CHECK_FALSE(gate.shown(changed));
        CHECK(gate.step(wish, false, 13.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, false, 13.25) == app::LoginSceneStep::Prepare);
    };
    drops([](auto& w) { w.on = false; });
    drops([](auto& w) { w.idle = false; });
    drops([](auto& w) { w.server = "other"; });

    app::LoginSceneGate gate;
    load_gate(gate, wish, 10.0);
    auto no_look = wish;
    no_look.has_look = false;
    CHECK(gate.step(no_look, false, 12.0) == app::LoginSceneStep::None); // stays standing
    CHECK_FALSE(gate.shown(no_look));
    CHECK(gate.shown(wish));
    auto no_area = wish;
    no_area.area = false;
    CHECK(gate.step(no_area, false, 12.0) == app::LoginSceneStep::None);
    CHECK_FALSE(gate.shown(no_area));
    CHECK(gate.step(wish, false, 12.0) == app::LoginSceneStep::None);
    CHECK(gate.shown(wish));
}

TEST_CASE("login scene gate: a failed load remembers the server until another one or the option is cycled") {
    const auto wish = full_wish();
    app::LoginSceneGate failed;
    prepare_gate(failed, wish, 10.0);
    CHECK(failed.step(wish, true, 11.0) == app::LoginSceneStep::Load);
    failed.loaded(false);
    CHECK_FALSE(failed.shown(wish));
    auto playing = wish;
    playing.idle = false;
    CHECK(failed.step(playing, true, 12.0) == app::LoginSceneStep::None);
    CHECK(failed.step(wish, true, 13.0) == app::LoginSceneStep::None);
    CHECK(failed.step(wish, true, 14.0) == app::LoginSceneStep::None); // same server stays failed

    // Option off and on again forgets the failure.
    auto off = wish;
    off.on = false;
    CHECK(failed.step(off, true, 15.0) == app::LoginSceneStep::None);
    CHECK(failed.step(wish, true, 16.0) == app::LoginSceneStep::None);
    CHECK(failed.step(wish, true, 16.25) == app::LoginSceneStep::Prepare);

    // Another server forgets the failure too.
    app::LoginSceneGate moved;
    prepare_gate(moved, wish, 10.0);
    REQUIRE(moved.step(wish, true, 11.0) == app::LoginSceneStep::Load);
    moved.loaded(false);
    auto other = wish;
    other.server = "other";
    CHECK(moved.step(other, true, 12.0) == app::LoginSceneStep::None);
    CHECK(moved.step(other, true, 12.25) == app::LoginSceneStep::Prepare);
    // And the first server may be tried again after another one was tried.
    CHECK(moved.step(wish, true, 13.0) == app::LoginSceneStep::Drop);
    CHECK(moved.step(wish, true, 14.0) == app::LoginSceneStep::None);
    CHECK(moved.step(wish, true, 14.25) == app::LoginSceneStep::Prepare);
}

TEST_CASE("login scene gate: device loss and gone") {
    const auto wish = full_wish();
    // A renderer restart requested is not a failure, whether loading or standing.
    {
        app::LoginSceneGate gate;
        prepare_gate(gate, wish, 10.0);
        CHECK(gate.step(wish, true, 11.0) == app::LoginSceneStep::Load);
        gate.device_lost(true, true);
        CHECK_FALSE(gate.shown(wish));
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
    }
    {
        app::LoginSceneGate gate;
        load_gate(gate, wish, 10.0);
        gate.device_lost(true, false);
        CHECK_FALSE(gate.shown(wish));
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
    }
    // A real loss while loading fails the server.
    {
        app::LoginSceneGate gate;
        prepare_gate(gate, wish, 10.0);
        REQUIRE(gate.step(wish, true, 11.0) == app::LoginSceneStep::Load);
        gate.device_lost(false, true);
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 13.0) == app::LoginSceneStep::None);
        auto other = wish;
        other.server = "other";
        CHECK(gate.step(other, true, 14.0) == app::LoginSceneStep::None);
        CHECK(gate.step(other, true, 14.25) == app::LoginSceneStep::Prepare);
    }
    // A real loss while standing: the first is Off, the second fails the server.
    {
        app::LoginSceneGate gate;
        load_gate(gate, wish, 10.0);
        gate.device_lost(false, false);
        CHECK_FALSE(gate.shown(wish));
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
        REQUIRE(gate.step(wish, true, 12.25) == app::LoginSceneStep::Load);
        gate.loaded(true);
        gate.device_lost(false, false);
        CHECK(gate.step(wish, true, 13.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 14.0) == app::LoginSceneStep::None);
    }
    // A real loss during Preparing, before anything is loading, is not a failure.
    {
        app::LoginSceneGate gate;
        prepare_gate(gate, wish, 10.0);
        gate.device_lost(false, false);
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
    }
    // A late loaded(true) after the scene was already gone does not bring it back.
    {
        app::LoginSceneGate gate;
        prepare_gate(gate, wish, 10.0);
        REQUIRE(gate.step(wish, true, 11.0) == app::LoginSceneStep::Load);
        gate.gone();
        gate.loaded(true);
        CHECK_FALSE(gate.shown(wish));
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
    }
    // The standing-loss count belongs to one server.
    {
        app::LoginSceneGate gate;
        auto first = wish;
        first.server = "first";
        auto second = wish;
        second.server = "second";
        load_gate(gate, first, 10.0);
        gate.device_lost(false, false);
        CHECK(gate.step(second, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(second, true, 12.25) == app::LoginSceneStep::Prepare);
        REQUIRE(gate.step(second, true, 12.25) == app::LoginSceneStep::Load);
        gate.loaded(true);
        gate.device_lost(false, false);
        CHECK(gate.step(second, true, 13.0) == app::LoginSceneStep::None);
        CHECK(gate.step(second, true, 13.25) == app::LoginSceneStep::Prepare);
    }
    // gone() unloads without counting as a failure.
    {
        app::LoginSceneGate gate;
        load_gate(gate, wish, 10.0);
        gate.gone();
        CHECK_FALSE(gate.shown(wish));
        CHECK(gate.step(wish, true, 12.0) == app::LoginSceneStep::None);
        CHECK(gate.step(wish, true, 12.25) == app::LoginSceneStep::Prepare);
    }
}

TEST_CASE("login scene gate: note tells when a picked character has no look yet") {
    const auto wish = full_wish();
    CHECK_FALSE(app::LoginSceneGate::note(wish));
    auto w = wish;
    w.has_look = false;
    CHECK(app::LoginSceneGate::note(w));
    w.picked = false;
    CHECK_FALSE(app::LoginSceneGate::note(w));
    w.picked = true;
    w.on = false;
    CHECK_FALSE(app::LoginSceneGate::note(w));
    w.on = true;
    w.idle = false;
    CHECK_FALSE(app::LoginSceneGate::note(w));
}

TEST_CASE("login scene prep: prepares heights and characters on its thread, takes, drops and starts again") {
    test::ScratchDir dir("login_scene_prep");
    std::filesystem::create_directories(dir.path() / "Resources");
    {
        std::ofstream racedata(dir.path() / "racedata.txt");
        constexpr int kSlowLines = 1000000; // keeps the thread busy so drop lands while it reads
        std::string slow;
        slow.reserve(static_cast<std::size_t>(kSlowLines) * 2);
        for (int i = 0; i < kSlowLines; ++i) slow += "1\n";
        racedata << slow << height_line(1, 5.5f, 4.5f);
    }
    std::ofstream(dir.path() / "Resources" / "moddat.ini") << "[HUM]\nROffset=2.5\n";
    GameDir game(dir.path());

    app::LoginScenePrep prep;
    CHECK_FALSE(prep.started());
    CHECK_FALSE(prep.ready());
    CHECK_FALSE(prep.take().heights);
    REQUIRE(prep.start(game, true, false, 1, 0, "clz"));
    CHECK(prep.started());
    REQUIRE(wait_prep_ready(prep));
    CHECK(prep.ready());
    auto result = prep.take();
    CHECK_FALSE(prep.started());
    CHECK_FALSE(prep.ready());
    REQUIRE(result.heights);
    CHECK(result.heights->default_height(1, 0) == doctest::Approx(5.5f));
    CHECK(result.heights->default_height(1, 1) == doctest::Approx(4.5f));
    CHECK(result.heights->roffset("HUM") == doctest::Approx(2.5f));
    REQUIRE(result.characters);
    CHECK(result.characters->loaded());
    prep.wait_ended();

    // Dropped while the thread reads, and started again once it has ended.
    app::LoginScenePrep dropping;
    REQUIRE(dropping.start(game, false, false, 1, 0, "clz"));
    dropping.drop();
    CHECK_FALSE(dropping.started());
    CHECK_FALSE(dropping.ready());
    REQUIRE(start_prep_soon(dropping, game, false, false, 1, 0));
    REQUIRE(wait_prep_ready(dropping));
    auto again = dropping.take();
    REQUIRE(again.heights);
    CHECK(again.heights->default_height(1, 0) == doctest::Approx(5.5f));
    CHECK_FALSE(again.characters);
    dropping.wait_ended();

    // The destructor waits for the thread too.
    {
        app::LoginScenePrep scoped;
        REQUIRE(scoped.start(game, true, false, 1, 0, "clz"));
    }
    CHECK(true);
}

TEST_CASE("login scene prep: a missing or broken game folder never crashes the thread") {
    SUBCASE("empty folder") {
        test::ScratchDir dir("login_scene_empty");
        GameDir game(dir.path());
        app::LoginScenePrep prep;
        REQUIRE(prep.start(game, true, false, 1, 0, "clz"));
        REQUIRE(wait_prep_ready(prep));
        auto result = prep.take();
        REQUIRE(result.heights);
        CHECK(result.heights->default_height(1, 0) == doctest::Approx(game::kDefaultHeight));
        prep.wait_ended();
    }
    SUBCASE("no folder at all") {
        GameDir empty;
        app::LoginScenePrep prep;
        REQUIRE(prep.start(empty, true, false, 1, 0, "clz"));
        REQUIRE(wait_prep_ready(prep));
        auto result = prep.take();
        REQUIRE(result.heights);
        prep.wait_ended();
    }
    SUBCASE("broken archives") {
        test::ScratchDir dir("login_scene_broken");
        const std::string garbage(4096, '\xff');
        std::ofstream(dir.path() / "global_chr.s3d", std::ios::binary) << garbage;
        std::ofstream(dir.path() / "clz_chr.s3d", std::ios::binary) << garbage;
        GameDir game(dir.path());
        app::LoginScenePrep prep;
        REQUIRE(prep.start(game, true, false, 1, 0, "clz"));
        REQUIRE(wait_prep_ready(prep));
        auto result = prep.take();
        REQUIRE(result.heights);
        prep.wait_ended();
    }
}

TEST_CASE("login scene: every playable race and gender model's bounds fit the login camera" *
          doctest::skip(!test::game_dir())) {
    const GameDir& game = *test::game_dir();
    app::LoginScenePrep prep;
    REQUIRE(prep.start(game, true, false, 1, 0, "clz"));
    REQUIRE(wait_prep_ready(prep));
    auto result = prep.take();
    REQUIRE(result.heights);
    REQUIRE(result.characters);
    CHECK(result.characters->loaded());
    const auto library = result.characters->library_for_zone(game, "clz");
    REQUIRE(library);

    constexpr std::array<std::uint32_t, 16> kPlayableRaces{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 128, 130, 330, 522};
    const View& view = kViews[0];
    for (std::uint32_t race : kPlayableRaces) {
        for (std::uint8_t gender : {std::uint8_t{0}, std::uint8_t{1}}) {
            const auto code = game::height_model_code(static_cast<std::int32_t>(race), gender);
            CAPTURE(race);
            CAPTURE(gender);
            CAPTURE(code);
            const auto model = library->model(code);
            REQUIRE(model);
            CHECK(model->bounds_max.x > model->bounds_min.x);
            CHECK(model->bounds_max.y > model->bounds_min.y);
            CHECK(model->bounds_max.z > model->bounds_min.z);
            game::Appearance look;
            const auto dressed = library->dress(*model, look);
            REQUIRE(dressed);
            render::ActorDraw actor;
            actor.model = model.get();
            actor.scale = 1.0f;
            const assets::AnimationClip* idle = model->clip("P01");
            if (!idle) idle = model->clip("O01");
            if (!idle) idle = model->clip("");
            const auto reach = app::login_scene_reach(actor, *dressed, idle);
            if (code == "OGM" || code == "HUM" || code == "TRM") {
                REQUIRE(reach);
                CHECK(reach->hi.y - reach->lo.y < model->bounds_max.y - model->bounds_min.y);
            }
            game::LoginCameraInput in;
            if (reach) {
                in.lo = {reach->lo.x, reach->lo.y, model->bounds_min.z};
                in.hi = {reach->hi.x, reach->hi.y, model->bounds_max.z};
            } else {
                in.lo = model->bounds_min;
                in.hi = model->bounds_max;
            }
            in.middle = {0.0f, 0.0f, (in.lo.z + in.hi.z) * 0.5f};
            in.area = view.area;
            in.width = view.width;
            in.height = view.height;
            in.min_distance = 1.0f;
            in.max_distance = 200.0f;
            const game::LoginCamera cam = game::login_scene_camera(in);
            CHECK(cam.fov_units == doctest::Approx(game::kStockFovUnits));
            check_camera_fits(in, cam);
        }
    }
    prep.wait_ended();
}
