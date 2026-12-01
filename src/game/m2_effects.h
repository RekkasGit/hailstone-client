#pragma once

// M2 spell effects (docs/m2-models.md "Spell effects"), for the M2 extension: an M2 model played as an EQ spell
// effect's stage (game/effect_hooks.h): its animated mesh and its particle emitters, as its first sequence plays.
//
// In the texture pack's m2/ folder, spells.txt, one line a stage, '#' starting a comment:
//   <effect> <stage> <model> [scale [seconds [keep]]]
// effect: the number a spell's record names (spellsnew.eff's); stage: cast or impact; model: an M2 in the archive
// folder (the pack's m2/assets.txt), else a file of that name in m2/; scale: its size in the zone (1 when not
// given); seconds: how long it emits (0 or not given: its first sequence's length, at least a second); keep: the
// game's own emitters of the stage play too (without it the M2 takes their place). Its textures are read as a zone's
// models' are: the archive folder, else a file of that name in m2/.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "assets/m2/m2.h"
#include "game/effect_hooks.h"

namespace hailstone::game {

struct M2EffectEntry {
    std::uint32_t effect = 0;
    EffectStage stage = EffectStage::Cast;
    std::string model;
    float scale = 1.0f;
    float seconds = 0.0f;
    bool keep = false;
};
// The lines that parse; each that does not adds a message ("line 3: ...") to `problems`.
std::vector<M2EffectEntry> parse_m2_effects(std::string_view text, std::vector<std::string>* problems = nullptr);

// A run of `model` scaled by `scale`, playing its first sequence: its mesh (with `skin`; none without), posed and
// drawn as its batches' animated colours, transparencies and texture coordinates say, while it emits, and its
// particle emitters and ribbons, emitting for `seconds` (0: its first sequence's length, at least a second). Additive
// batches, emitters and ribbons (blends 3 and 4) are drawn added, the others but the modulating ones (5 and 6, not
// drawn) blended by alpha; particle heads face the camera, tails are streaks back along the particle's velocity.
// `seconds` below 0: for ever, its first sequence looping (an item's glow). `item_parts`: a held item's own model, of
// which only the emitters, the ribbons and the batches its still mesh leaves out are drawn (assets::m2_posed_batch).
// Null for a model with nothing to draw.
std::unique_ptr<EffectRun> make_m2_effect(std::shared_ptr<const assets::M2Model> model,
                                          std::shared_ptr<const assets::M2Skin> skin, float scale, float seconds,
                                          bool item_parts = false);

// The effect source (game/effect_hooks.h): the entry of the pack's m2/spells.txt for the stage, its model read
// once for each pack; its textures.
std::unique_ptr<EffectRun> m2_spell_effect(std::uint32_t effect, EffectStage stage, bool& replaces);
std::optional<std::vector<std::byte>> m2_effect_texture(std::string_view name);
// The looping effect source (EffectSource::model_effect): `model` read as a stage's is (the archive folder, else
// m2/; an .mdx or .mdl name as the .m2), playing for ever; null when it does not read or has nothing to draw.
// `item_parts`: a held item's own model's moving parts (make_m2_effect).
std::unique_ptr<EffectRun> m2_model_effect(std::string_view model, float scale, bool item_parts);

// Registers the effect source; once, any number of calls. False when the list was full.
bool register_m2_effects();

} // namespace hailstone::game
