// app/login_scene_reach.h: the standing pose's real width, sampled from the idle clip.
#include <doctest/doctest.h>

#include <cmath>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "app/login_scene_reach.h"
#include "assets/character.h"
#include "render/actor_draw.h"

using namespace hailstone;

namespace {

// Two bones at the origin: bone 0 turns in the idle clip, bone 1 holds a point outside the body.
assets::CharacterModel reach_model() {
    assets::CharacterModel model;
    model.code = "TST";
    model.bone_names = {"TST_ROOT_DAG", "TST_HAND_DAG"};
    model.parents = {-1, -1};
    model.order = {0, 1};
    // The T-pose is 10 wide (y from -5 to 5).
    model.bounds_min = {-1.0f, -5.0f, 0.0f};
    model.bounds_max = {1.0f, 5.0f, 4.0f};
    assets::AnimationClip rest;
    rest.frame_ms = 100;
    rest.frame_count = 1;
    rest.tracks.resize(2);
    rest.tracks[0].push_back(assets::BonePose{});
    rest.tracks[1].push_back(assets::BonePose{});
    model.clips[""] = rest;
    return model;
}

// The idle clip turns bone 0 about x, bringing (0, +-5, 0) to (0, +-2, +-...): width 4.
assets::AnimationClip idle_clip() {
    assets::AnimationClip idle;
    idle.frame_ms = 100;
    idle.frame_count = 1;
    idle.tracks.resize(2);
    assets::BonePose turn;
    turn.rotation = glm::angleAxis(std::acos(0.4f), glm::vec3(1.0f, 0.0f, 0.0f));
    idle.tracks[0].push_back(turn);
    idle.tracks[1].push_back(assets::BonePose{});
    return idle;
}

assets::CharacterMesh body_mesh() {
    assets::CharacterMesh mesh;
    for (float y : {-5.0f, 5.0f}) {
        assets::SkinnedVertex v;
        v.position = {0.0f, y, 0.0f};
        v.bones[0] = 0;
        mesh.vertices.push_back(v);
    }
    return mesh;
}

render::ActorDraw actor_for(const assets::CharacterModel& model) {
    render::ActorDraw actor;
    actor.model = &model;
    actor.scale = 1.0f;
    return actor;
}

} // namespace

TEST_CASE("login scene reach: the idle pose is narrower than the T-pose") {
    const assets::CharacterModel model = reach_model();
    const assets::AnimationClip idle = idle_clip();
    const assets::CharacterMesh mesh = body_mesh();
    const auto reach = app::login_scene_reach(actor_for(model), mesh, &idle);
    REQUIRE(reach);
    CHECK(reach->hi.y - reach->lo.y == doctest::Approx(4.0f).epsilon(0.001));
    CHECK(reach->lo.y == doctest::Approx(-2.0f).epsilon(0.001));
    CHECK(reach->hi.y == doctest::Approx(2.0f).epsilon(0.001));
}

TEST_CASE("login scene reach: a held point outside the body counts") {
    const assets::CharacterModel model = reach_model();
    const assets::AnimationClip idle = idle_clip();
    assets::CharacterMesh mesh = body_mesh();
    assets::SkinnedVertex held;
    held.position = {0.0f, 8.0f, 0.0f};
    held.bones[0] = 1;
    mesh.vertices.push_back(held);
    const auto reach = app::login_scene_reach(actor_for(model), mesh, &idle);
    REQUIRE(reach);
    CHECK(reach->lo.y == doctest::Approx(-2.0f).epsilon(0.001));
    CHECK(reach->hi.y == doctest::Approx(8.0f).epsilon(0.001));
}

TEST_CASE("login scene reach: without a clip or without points there is no result") {
    const assets::CharacterModel model = reach_model();
    const assets::AnimationClip idle = idle_clip();
    const assets::CharacterMesh mesh = body_mesh();
    CHECK_FALSE(app::login_scene_reach(actor_for(model), mesh, nullptr));
    const assets::CharacterMesh empty;
    CHECK_FALSE(app::login_scene_reach(actor_for(model), empty, &idle));
}
