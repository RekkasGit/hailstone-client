#include <doctest/doctest.h>

#include <array>
#include <string>
#include <vector>

#include "app/debug_m2_creature.h"

using namespace hailstone::app;

TEST_CASE("/debug_m2_creature_change: a row and a scale, off, and what is refused") {
    auto c = parse_creature_change("16880 1");
    REQUIRE(c);
    CHECK_FALSE(c->off);
    CHECK(c->display == 16880);
    CHECK(c->scale == doctest::Approx(1.0f));
    c = parse_creature_change("  165   0.65 ");
    REQUIRE(c);
    CHECK(c->display == 165);
    CHECK(c->scale == doctest::Approx(0.65f));
    c = parse_creature_change("165");
    REQUIRE(c);
    CHECK(c->scale == doctest::Approx(1.0f));
    c = parse_creature_change("off");
    REQUIRE(c);
    CHECK(c->off);

    std::string error;
    CHECK_FALSE(parse_creature_change("", &error));
    CHECK(error.find("usage") != std::string::npos);
    CHECK_FALSE(parse_creature_change("1 2 3", &error));
    CHECK_FALSE(parse_creature_change("wolf", &error));
    CHECK(error.find("creaturedisplay") != std::string::npos);
    CHECK_FALSE(parse_creature_change("0", &error));
    CHECK_FALSE(parse_creature_change("-5", &error));
    CHECK_FALSE(parse_creature_change("165 0", &error));
    CHECK(error.find("scale") != std::string::npos);
    CHECK_FALSE(parse_creature_change("165 -1", &error));
    CHECK_FALSE(parse_creature_change("165 big", &error));
    CHECK_FALSE(parse_creature_change("165 nan", &error));
}

TEST_CASE("/debug_m2_creature_grip: show, none, a point's grip, and what is refused") {
    auto c = parse_creature_grip("");
    REQUIRE(c);
    CHECK(c->show);
    c = parse_creature_grip(" none ");
    REQUIRE(c);
    CHECK(c->none);
    c = parse_creature_grip("right 0 90 0");
    REQUIRE(c);
    CHECK_FALSE(c->show);
    CHECK(c->points == std::array<bool, 3>{true, false, false});
    CHECK(c->grip == hailstone::assets::HandGrip{0.0f, 90.0f, 0.0f, glm::vec3(0.0f)});
    c = parse_creature_grip("all 90 -45 180 0.5 0 -1");
    REQUIRE(c);
    CHECK(c->points == std::array<bool, 3>{true, true, true});
    CHECK(c->grip.offset == glm::vec3(0.5f, 0.0f, -1.0f));
    c = parse_creature_grip("shield 0 0 0");
    REQUIRE(c);
    CHECK(c->points[hailstone::assets::kGripShield]);

    std::string error;
    CHECK_FALSE(parse_creature_grip("right 0 90", &error));
    CHECK(error.find("usage") != std::string::npos);
    CHECK_FALSE(parse_creature_grip("right 0 90 0 1", &error));
    CHECK_FALSE(parse_creature_grip("foot 0 0 0", &error));
    CHECK(error.find("right, left, shield or all") != std::string::npos);
    CHECK_FALSE(parse_creature_grip("left 0 x 0", &error));
    CHECK(error.find("degrees") != std::string::npos);
    CHECK_FALSE(parse_creature_grip("left 0 nan 0", &error));

    // The race block's lines: the offset only when it is not 0.
    hailstone::assets::HandGrips grips{};
    CHECK(grip_lines(grips) == std::vector<std::string>{"no grips"});
    grips[hailstone::assets::kGripRight] = {0.0f, 90.0f, 0.0f, glm::vec3(0.0f)};
    grips[hailstone::assets::kGripShield] = {0.0f, 0.0f, 0.0f, glm::vec3(0.0f, 0.25f, 0.0f)};
    CHECK(grip_lines(grips) ==
          std::vector<std::string>{"grip_right = 0 90 0", "grip_left = 0 0 0", "grip_shield = 0 0 0 0 0.25 0"});
}
