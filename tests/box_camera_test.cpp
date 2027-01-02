// The camera kept for each box a window shows (app/box_camera.h). The window's own part of it (ClientApp::
// keep_box_camera, restore_box_camera) needs a window, and is not covered here.
#include <doctest/doctest.h>

#include "app/box_camera.h"

using namespace hailstone;

TEST_CASE("Box camera: each box gets its own back, and a new one keeps the window's") {
    app::BoxCameras cameras;
    CHECK_FALSE(cameras.enter("World/A")); // (the first box: nothing to put back)
    app::BoxCamera a;
    a.selection.type = game::kCameraWheelFollow;
    a.selection.set_zoom(30.0f);
    a.orbit = 1.0f;
    a.orbit_pitch = -0.5f;
    a.pitch = 0.25f;
    a.look = 0.125f;
    a.iso.yaw = 2.0f;
    cameras.keep("World/A", a);

    // B was never shown: A's, the camera the window has.
    CHECK_FALSE(cameras.knows("World/B"));
    auto b = cameras.enter("World/B");
    REQUIRE(b);
    CHECK(b->orbit == 1.0f);
    CHECK(b->selection.distance == 30.0f);
    b->selection.type = game::kCameraIsometric;
    b->orbit = -2.0f;
    cameras.keep("World/B", *b);

    const auto again = cameras.enter("World/A");
    REQUIRE(again);
    CHECK(again->selection.type == game::kCameraWheelFollow);
    CHECK(again->selection.distance == 30.0f);
    CHECK(again->orbit == 1.0f);
    CHECK(again->orbit_pitch == -0.5f);
    CHECK(again->pitch == 0.25f);
    CHECK(again->look == 0.125f);
    CHECK(again->iso.yaw == 2.0f);
    CHECK(cameras.enter("World/B")->orbit == -2.0f);
    // The same name on another world is another character: a new box, with the last one's.
    CHECK_FALSE(cameras.knows("Other/A"));
    CHECK(cameras.enter("Other/A")->orbit == -2.0f);
    // Kept again: the latest.
    a.orbit = 3.0f;
    cameras.keep("World/A", a);
    CHECK(cameras.enter("World/A")->orbit == 3.0f);
}

TEST_CASE("Box camera: a knocked out character's is the one it had before, its zoom too") {
    game::CameraSelection s;
    s.type = game::kCameraWheelFollow;
    s.set_zoom(25.0f);
    CHECK(app::selection_to_keep(s, std::nullopt, 100.0f).distance == 25.0f);
    const int before = s.type;
    game::select_camera(s, game::kCameraOverhead, 100.0f); // as the knockout does
    REQUIRE(s.distance == 0.0f);
    const auto kept = app::selection_to_keep(s, before, 100.0f);
    CHECK(kept.type == game::kCameraWheelFollow);
    CHECK(kept.distance == 25.0f); // (0 would glide into first person)
    // From first person: back to it.
    game::CameraSelection first;
    game::select_camera(first, game::kCameraOverhead, 100.0f);
    const auto eye = app::selection_to_keep(first, game::kCameraFirstPerson, 100.0f);
    CHECK(eye.type == game::kCameraFirstPerson);
    CHECK(eye.distance == 0.0f);
}
