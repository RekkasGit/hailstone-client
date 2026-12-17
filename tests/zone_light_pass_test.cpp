#include <doctest/doctest.h>

#include "render/zone_light_pass.h"

#include <cstddef>
#include <utility>

using namespace hailstone::render;

TEST_CASE("zone light pass: each rate's word names it, and parses back to it") {
    for (std::size_t i = 0; i < kZoneLightRateNames.size(); ++i) {
        const auto rate = static_cast<ZoneLightRate>(i);
        CHECK(zone_light_rate_name(rate) == kZoneLightRateNames[i]);
        const auto parsed = parse_zone_light_rate(kZoneLightRateNames[i]);
        REQUIRE(parsed.has_value());
        CHECK(*parsed == rate);
    }
    CHECK(parse_zone_light_rate("off") == ZoneLightRate::Off);
    CHECK(parse_zone_light_rate("2x2") == ZoneLightRate::Quad);
}

TEST_CASE("zone light pass: other words name no rate") {
    CHECK_FALSE(parse_zone_light_rate("OFF").has_value()); // case matters
    CHECK_FALSE(parse_zone_light_rate("2x3").has_value());
    CHECK_FALSE(parse_zone_light_rate("1x2").has_value());
    CHECK_FALSE(parse_zone_light_rate("").has_value());
    CHECK_FALSE(parse_zone_light_rate("2x2 ").has_value());
}

TEST_CASE("zone light pass: the fragment size of each rate") {
    auto size = [](ZoneLightRate rate) {
        const FragmentSize s = zone_light_fragment_size(rate);
        return std::pair{s.width, s.height};
    };
    CHECK(size(ZoneLightRate::Off) == std::pair{1u, 1u});
    CHECK(size(ZoneLightRate::Full) == std::pair{1u, 1u});
    CHECK(size(ZoneLightRate::Wide) == std::pair{2u, 1u});
    CHECK(size(ZoneLightRate::Quad) == std::pair{2u, 2u});
}
