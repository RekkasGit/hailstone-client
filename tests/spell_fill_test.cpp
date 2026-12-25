#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "game/particles.h"
#include "render/spell_fill.h"

using namespace hailstone;
using namespace hailstone::render;

namespace {

game::ParticleSystem one_spell_emitter() {
    game::ParticleSystem system;
    system.add_definition(assets::EmitterDefinition{});
    system.set_still(game::EmitterKey::spell(5, 7), 0, std::vector<game::Particle>(1));
    return system;
}

void step_one(SpellFillBudget& budget, game::ParticleSystem& system, float fill, double seconds,
              std::uint32_t player = 999, std::uint32_t shown = 1) {
    const std::array<std::uint32_t, 1> showns{shown};
    const std::array<float, 1> fills{fill};
    const SpellFill f{true, player, seconds};
    budget.step(f, std::span<const game::Emitter>(system.emitters()), std::span<const std::uint32_t>(showns),
                std::span<const float>(fills));
}

} // namespace

TEST_CASE("Spell fill: limit, rest, cap, keep, edge and rank") {
    CHECK(spell_fill_limit(0.0f) == doctest::Approx(0.0f));
    CHECK(spell_fill_limit(150.0f) == doctest::Approx(150.0f));
    CHECK(spell_fill_limit(151.0f) == doctest::Approx(149.2667f));
    CHECK(spell_fill_limit(225.0f) == doctest::Approx(95.0f));
    CHECK(spell_fill_limit(299.0f) == doctest::Approx(40.7333f));
    CHECK(spell_fill_limit(300.0f) == doctest::Approx(40.0f));
    CHECK(spell_fill_limit(631.0f) == doctest::Approx(40.0f));

    CHECK(spell_fill_rest(40.0f, 0.0f) == doctest::Approx(40.0f));
    CHECK(spell_fill_rest(40.0f, 30.0f) == doctest::Approx(10.0f));
    CHECK(spell_fill_rest(40.0f, 35.0f) == doctest::Approx(10.0f));
    CHECK(spell_fill_rest(150.0f, 140.0f) == doctest::Approx(37.5f));

    const std::array<float, 4> fills{1.0f, 3.0f, 10.0f, 50.0f};
    CHECK(std::isinf(spell_fill_cap(fills, 64.0f)));
    CHECK(spell_fill_cap(fills, 63.9f) == doctest::Approx(49.9f));
    CHECK(spell_fill_cap(fills, 40.0f) == doctest::Approx(26.0f));
    CHECK(spell_fill_cap(fills, 20.0f) == doctest::Approx(8.0f));
    CHECK(spell_fill_cap(fills, 10.0f) == doctest::Approx(3.0f));
    CHECK(std::isinf(spell_fill_cap(std::span<const float>(), 10.0f)));

    CHECK(spell_keep_step(1.0f, 0.1f, 0.15f) == doctest::Approx(0.5f));
    CHECK(spell_keep_step(1.0f, 0.6f, 0.15f) == doctest::Approx(0.6f));
    CHECK(spell_keep_step(0.25f, 1.0f, 0.5f) == doctest::Approx(0.5f));
    CHECK(spell_keep_step(0.8f, 1.0f, 0.5f) == doctest::Approx(1.0f));
    CHECK(spell_keep_step(0.5f, 0.1f, 0.0f) == doctest::Approx(0.5f));

    CHECK(spell_keep_upper(1.0f) == doctest::Approx(1.0f));
    CHECK(spell_keep_upper(0.9f) == doctest::Approx(1.0f));
    CHECK(spell_keep_upper(0.5f) == doctest::Approx(0.575f));

    CHECK(spell_keep_alpha(0.425f, 0.5f) == doctest::Approx(1.0f));
    CHECK(spell_keep_alpha(0.5f, 0.5f) == doctest::Approx(0.5f));
    CHECK(spell_keep_alpha(0.575f, 0.5f) == doctest::Approx(0.0f));
    CHECK(spell_keep_alpha(0.8f, 0.9f) == doctest::Approx(1.0f));
    CHECK(spell_keep_alpha(0.9f, 0.9f) == doctest::Approx(0.5f));
    CHECK(spell_keep_alpha(0.99f, 0.9f) == doctest::Approx(0.05f));
    CHECK(spell_keep_alpha(0.9999f, 1.0f) == doctest::Approx(1.0f));
    CHECK(spell_keep_alpha(0.0f, 0.0f) == doctest::Approx(0.0f));
    for (int ri = 0; ri < 20; ++ri) {
        const float rank = static_cast<float>(ri) * 0.05f;
        float prev = 0.0f;
        for (int ki = 1; ki <= 100; ++ki) {
            const float alpha = spell_keep_alpha(rank, static_cast<float>(ki) * 0.01f);
            CHECK(alpha + 1e-6f >= prev);
            prev = alpha;
        }
    }

    CHECK(game::birth_rank(0) == doctest::Approx(0.0f));
    CHECK(game::birth_rank(1) == doctest::Approx(0.618034f));
    CHECK(game::birth_rank(2) == doctest::Approx(0.236068f));
    int below = 0;
    for (std::uint32_t n = 0; n < 100; ++n) {
        CHECK(game::birth_rank(n) >= 0.0f);
        CHECK(game::birth_rank(n) < 1.0f);
        if (game::birth_rank(n) < 0.25f) ++below;
    }
    CHECK(below >= 23);
    CHECK(below <= 27);
}

TEST_CASE("Spell fill budget: keeps move over time, group by effect and drop unseen ones") {
    auto system = one_spell_emitter();
    SpellFillBudget budget;
    step_one(budget, system, 100.0f, 0.0);
    CHECK(budget.keep(0) == doctest::Approx(1.0f));
    CHECK_FALSE(budget.cuts());
    step_one(budget, system, 300.0f, 0.15);
    CHECK(budget.keep(0) == doctest::Approx(0.5f));
    CHECK(budget.cuts());
    step_one(budget, system, 300.0f, 0.30);
    CHECK(budget.keep(0) == doctest::Approx(0.25f));
    step_one(budget, system, 300.0f, 0.45);
    CHECK(budget.keep(0) == doctest::Approx(0.13333f));
    step_one(budget, system, 300.0f, 0.45);
    CHECK(budget.keep(0) == doctest::Approx(0.13333f));
    step_one(budget, system, 100.0f, 0.95);
    CHECK(budget.keep(0) == doctest::Approx(0.26667f));
    step_one(budget, system, 100.0f, 1.45);
    CHECK(budget.keep(0) == doctest::Approx(0.53333f));
    step_one(budget, system, 100.0f, 1.95);
    CHECK(budget.keep(0) == doctest::Approx(1.0f));
    CHECK_FALSE(budget.cuts());

    // Two emitters of one key count as one effect (uneven fills would give two different shares if split).
    std::vector<game::Emitter> two(2);
    two[0].key = game::EmitterKey::spell(5, 7);
    two[1].key = game::EmitterKey::spell(5, 7);
    const std::array<std::uint32_t, 2> shown{1, 1};
    const std::array<float, 2> fills{100.0f, 200.0f};
    SpellFillBudget grouped;
    const SpellFill f{true, 999, 0.0};
    grouped.step(f, std::span<const game::Emitter>(two), std::span<const std::uint32_t>(shown),
                 std::span<const float>(fills));
    CHECK(grouped.keep(0) == doctest::Approx(0.13333f));
    CHECK(grouped.keep(1) == doctest::Approx(0.13333f));
    CHECK(grouped.cuts());

    // An effect unseen for one step is dropped and comes back at its target.
    SpellFillBudget unseen;
    step_one(unseen, system, 300.0f, 0.0);
    CHECK(unseen.keep(0) == doctest::Approx(0.13333f));
    step_one(unseen, system, 0.0f, 0.01, 999, 0);
    CHECK(unseen.keep(0) == doctest::Approx(1.0f));
    CHECK_FALSE(unseen.cuts());
    step_one(unseen, system, 300.0f, 0.02);
    CHECK(unseen.keep(0) == doctest::Approx(0.13333f));

    // New at fill 300: at its target at once.
    SpellFillBudget fresh;
    step_one(fresh, system, 300.0f, 0.0);
    CHECK(fresh.keep(0) == doctest::Approx(0.13333f));

    // The player's own spell stays whole.
    SpellFillBudget own;
    step_one(own, system, 300.0f, 0.0, 5);
    CHECK(own.keep(0) == doctest::Approx(1.0f));
    CHECK_FALSE(own.cuts());

    // Fill swaying 149 / 151 at 60 a second for 2 s: no jump at the trigger.
    SpellFillBudget sway;
    for (int i = 0; i < 120; ++i) {
        const float fill = i % 2 == 0 ? 149.0f : 151.0f;
        step_one(sway, system, fill, static_cast<double>(i) / 60.0);
        CHECK(sway.keep(0) >= 0.9885f);
        CHECK(sway.keep(0) <= 1.0f);
    }

    // Turned off: keep 1 at once.
    step_one(fresh, system, 300.0f, 0.5);
    CHECK(fresh.cuts());
    const std::array<std::uint32_t, 1> showns{1};
    const std::array<float, 1> fills_one{300.0f};
    const SpellFill off{false, 999, 0.6};
    fresh.step(off, std::span<const game::Emitter>(system.emitters()), std::span<const std::uint32_t>(showns),
               std::span<const float>(fills_one));
    CHECK(fresh.keep(0) == doctest::Approx(1.0f));
    CHECK_FALSE(fresh.cuts());
}
