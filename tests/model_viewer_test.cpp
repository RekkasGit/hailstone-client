// Model viewer lighting and frame recording (app/model_viewer.h).

#include <doctest/doctest.h>

#include "app/model_viewer.h"

using namespace hailstone;

TEST_CASE("model viewer --record: every frame, or every Nth, to numbered files in the folder") {
    const std::filesystem::path dir = "clip";
    CHECK(app::record_frame_path(dir, 0, 1) == dir / "frame_00000.png");
    CHECK(app::record_frame_path(dir, 7, 1) == dir / "frame_00007.png");
    // Every third: frames 0, 3, 6 ... numbered on, with no gaps.
    CHECK(app::record_frame_path(dir, 3, 3) == dir / "frame_00001.png");
    CHECK(app::record_frame_path(dir, 6, 3) == dir / "frame_00002.png");
    CHECK_FALSE(app::record_frame_path(dir, 4, 3));
    CHECK(app::record_frame_path(dir, 4, 0) == dir / "frame_00004.png"); // 0 or less: every frame
    CHECK_FALSE(app::record_frame_path({}, 0, 1));                      // no folder: nothing recorded
    CHECK_FALSE(app::record_frame_path(dir, -1, 1));
}

TEST_CASE("model viewer: --armor-min-brightness reaches the default classic lighting") {
    app::ModelViewerOptions opts;
    CHECK_FALSE(opts.modern);
    CHECK(opts.classic_lighting().to_light.w == 0.0f);
    opts.armor_min_brightness = 30;
    const auto lighting = opts.classic_lighting();
    CHECK(lighting.to_light.w == doctest::Approx(0.3f));
    CHECK(lighting.ambient == render::classic_full_bright().ambient);
}
