// app/overlay_sight.h: a plate's or bubble's line of sight kept between frames, its rays capped a frame.
#include <doctest/doctest.h>

#include <array>
#include <cstdint>

#include "app/overlay_sight.h"

using namespace hailstone::app;

TEST_CASE("Overlay sight: cast again when the camera or head moves, time passes, or the spawn or collision changes") {
    const glm::vec3 camera(0.0f), head(10.0f, 0.0f, 5.0f);
    const OverlaySight sight{7, 1000, 3, camera, head, true};
    CHECK_FALSE(overlay_sight_due(sight, 7, 3, 1050, camera, head));
    CHECK_FALSE(overlay_sight_due(sight, 7, 3, 1050, camera + glm::vec3(0.2f, 0.0f, 0.0f), head)); // under a quarter
    CHECK(overlay_sight_due(sight, 7, 3, 1050, camera + glm::vec3(0.3f, 0.0f, 0.0f), head));
    CHECK(overlay_sight_due(sight, 7, 3, 1050, camera, head + glm::vec3(0.0f, 0.0f, 0.3f)));
    CHECK(overlay_sight_due(sight, 7, 3, 1100, camera, head)); // a tenth of a second
    CHECK(overlay_sight_due(sight, 7, 3, 999, camera, head));  // a clock that went back
    CHECK(overlay_sight_due(sight, 8, 3, 1050, camera, head)); // another spawn in the slot
    CHECK(overlay_sight_due(sight, 7, 4, 1050, camera, head)); // the collision changed (a door)
}

TEST_CASE("Overlay sight: a crowd's rays fall due together and are spread over frames, the rest keeping their answers") {
    constexpr std::size_t kPlates = 60;
    std::array<OverlaySight, kPlates> sights{};
    OverlaySightBudget budget;
    int casts = 0;
    const auto frame = [&](std::uint64_t time, const glm::vec3& camera, bool answer) {
        budget.begin();
        int visible = 0;
        for (std::size_t i = 0; i < kPlates; ++i)
            visible += overlay_sight(sights[i], budget, i + 1, 1, time, camera, glm::vec3(float(i), 0.0f, 5.0f),
                                     [&] {
                                         ++casts;
                                         return answer;
                                     })
                           ? 1
                           : 0;
        return visible;
    };
    // New plates: the first frame casts the cap's worth; the others, not cast for yet, are not shown.
    CHECK(frame(1000, glm::vec3(0.0f), true) == int(kOverlaySightsPerFrame));
    CHECK(casts == int(kOverlaySightsPerFrame));
    CHECK(frame(1001, glm::vec3(0.0f), true) == int(2 * kOverlaySightsPerFrame));
    CHECK(frame(1002, glm::vec3(0.0f), true) == int(kPlates));
    CHECK(casts == int(kPlates));
    // Nothing moved: no ray.
    frame(1003, glm::vec3(0.0f), true);
    CHECK(casts == int(kPlates));
    // The camera moves: all fall due at once, but a frame casts the cap alone and the rest keep their last answer.
    casts = 0;
    CHECK(frame(1004, glm::vec3(1.0f, 0.0f, 0.0f), false) == int(kPlates - kOverlaySightsPerFrame));
    CHECK(casts == int(kOverlaySightsPerFrame));
    frame(1005, glm::vec3(1.0f, 0.0f, 0.0f), false);
    CHECK(frame(1006, glm::vec3(1.0f, 0.0f, 0.0f), false) == 0);
    CHECK(casts == int(kPlates));
    CHECK(budget.left() == kOverlaySightsPerFrame - (kPlates - 2 * kOverlaySightsPerFrame));
}
