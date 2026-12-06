#include <doctest/doctest.h>

#include <string>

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
