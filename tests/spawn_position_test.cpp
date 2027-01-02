#include <doctest/doctest.h>

#include <bit>
#include <cstdint>

#include "net/spawn_position.h"

using namespace hailstone::game::mechanics;

TEST_CASE("Spawn position: a stop clears velocities and keeps coordinates") {
    PackedPosition words{8u << 12, 64u | (128u << 13), 16u | (40u << 19), (24u << 10) | 66u, (64u << 10) | 66u};
    REQUIRE(clear_stopped_motion(words));
    CHECK_FALSE(clear_stopped_motion(words));
    SpawnPhysics p;
    unpack_spawn_position(p, words, {});
    CHECK(p.y == 1.0f);
    CHECK(p.x == 2.0f);
    CHECK(p.z == 3.0f);
    CHECK(p.heading == 10.0f);
    CHECK(p.speed_y == 0.0f);
    CHECK(p.speed_x == 0.0f);
    CHECK(p.speed_z == 0.0f);
    CHECK(p.speed_heading == 0.0f);
    CHECK(p.speed_run == 0.0f);
}

TEST_CASE("Spawn position: levitation keeps a five-unit step and follows a larger move") {
    SpawnPhysics p;
    p.z = 2.0f;
    PackedPosition words{};
    words[3] = 56u << 10;
    unpack_spawn_position(p, words, {.levitating = true});
    CHECK(p.z == 2.0f);
    words[3] = 57u << 10;
    unpack_spawn_position(p, words, {.levitating = true});
    CHECK(p.z == 7.125f);
}

TEST_CASE("Spawn position: restoring height quiets a signalling NaN and preserves its payload") {
    SpawnPhysics p;
    p.z = std::bit_cast<float>(std::uint32_t{0x7f800123});
    PackedPosition words{};
    words[1] = 64;
    unpack_spawn_position(p, words, {.vf54 = true});
    CHECK(std::bit_cast<std::uint32_t>(p.z) == 0x7fc00123u);
    CHECK(p.speed_z == 0.0f);
}
