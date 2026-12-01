#pragma once

// M2 models in zones (docs/m2wmo.md "Models in zones"), for the M2/WMO extension: the look only, as the glTF model
// overrides are (assets/model_overrides.h); collision, picking and every rule keep the zone's own meshes.
//
// In the texture pack's models/<zone>/ folder:
//   - <object>.m2: an M2 file (its <object>00.skin beside it) drawn in place of the zone object of that name, as a
//     .glb is;
//   - <object>.m2ref: a few lines naming an M2 (in the archive folder, hailstone.ini assets.mpq, or a file beside
//     it) with a scale and a turn, drawn in place of that object;
//   - placements.txt: objects added to the zone, each a model file of that folder (.m2, .m2ref or .glb) at a place
//     in the zone's frame. An added object is drawn only: nothing collides with it.
// The models' BLP textures are read from the archive folder, else from a file of the same name in that models
// folder, and given to the zone (Zone::generated_files) when it loads.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "assets/item_model_hooks.h"
#include "assets/model_overrides.h"


namespace hailstone::assets {

// An .m2ref file: key = value lines; '#' starts a comment.
//   model = <name in the archive folder>    or    file = <an .m2 beside the .m2ref>
//   scale = <factor>     (1 when not given: the model's own units)
//   turn = <degrees>     (about the up axis, counter-clockwise seen from above; 0 when not given)
//   texture = <a BLP>    (for the model's replaceable textures, the slots the game's data tables would fill: an
//                         item's or a creature's skin; without it those batches are left out)
//   roll = <degrees>     (about the forward axis, x; 0 when not given)
//   tilt = <degrees>     (about the left axis, y; 0 when not given)
//   offset = <x> <y> <z> (added after the scale and the turns; 0 0 0 when not given)
//   kind = <how it is held>  (item models only: other, blade, shield or whip; not given: the game's rules for the
//                         number decide)
// The model is scaled, then rolled, tilted and turned in that order, then moved by the offset.
struct M2Ref {
    std::string model;          // a name in the archives, or empty
    std::filesystem::path file; // a file relative to the .m2ref's folder, or empty
    float scale = 1.0f;
    float turn = 0.0f;
    float roll = 0.0f;
    float tilt = 0.0f;
    glm::vec3 offset{0.0f};
    std::string texture; // a name in the archives, or a file beside the models; empty: none
    HeldKind kind = HeldKind::Default;
};
std::optional<M2Ref> parse_m2ref(std::string_view text, std::string* error = nullptr);

// One line of placements.txt: `<model file> <x> <y> <z> [turn [scale]]`, '#' starting a comment. x, y and z are the
// zone's frame: the three numbers /loc prints, in its order (the zone's own placements' frame, game::door_transform).
// turn is in degrees, counter-clockwise seen from above.
struct AddedObject {
    std::string file;
    glm::vec3 position{0.0f};
    float turn = 0.0f;
    float scale = 1.0f;
};
// The lines that parse; each line that does not adds a message ("line 3: ...") to `problems`.
std::vector<AddedObject> parse_placements(std::string_view text, std::vector<std::string>* problems = nullptr);

// The model loaders (assets/model_overrides.h ModelLoader) for .m2 and .m2ref files.
std::optional<LoadedModel> load_m2_file(const std::filesystem::path& path, std::string* error);
std::optional<LoadedModel> load_m2ref_file(const std::filesystem::path& path, std::string* error);

// Scales `mesh` by `scale` and turns it `turn_degrees` about the up axis (counter-clockwise seen from above).
void scale_and_turn(Mesh& mesh, float scale, float turn_degrees);
// Places `mesh` as `ref` says: scale, roll, tilt, turn, then the offset.
void place_by_ref(Mesh& mesh, const M2Ref& ref);

// Item models (docs/m2wmo.md "Item models", assets/item_model_hooks.h): the texture pack's
// m2/eq_item_model_overrides.txt (assets/m2/override_text.h), a [model <n>] block for each item model number IT<n>:
//   m2model = <name>        the M2: a name in the archive folder, else a file in m2/ (its skin beside it). Not
//                           given: the game's model of the number is kept (below kFirstExtraItemModel; from there up
//                           a block must give one)
//   m2texture = <a BLP>     drawn in the M2's replaceable texture slots (an item's skin)
//   kind, scale, turn, roll, tilt, offset    as an .m2ref's
//   item_visual = <n>       a glow: ItemVisuals row n of the archive folder, its 5 slots on attachments 0 to 4
//   effect<0-4>_m2model = <name> | none      a glow model on that attachment, or none: that slot left empty
//   effect<0-4>_scale = <factor>             its size
// The glows are read and kept, not yet drawn (docs/todo.md). Its textures are read as a zone's are: the archive
// folder, else a file of that name in m2/. The file is read again each time the pack is set; each model is read
// once for it.
struct ItemGlowSlot {
    std::string m2model; // "none": the slot is left empty
    std::optional<float> scale;
};
struct EqItemModelOverride {
    std::int32_t number = 0;
    std::string m2model;
    std::string m2texture;
    float scale = 1.0f;
    float turn = 0.0f;
    float roll = 0.0f;
    float tilt = 0.0f;
    glm::vec3 offset{0.0f};
    HeldKind kind = HeldKind::Default;
    std::int32_t item_visual = 0; // 0: none
    std::array<ItemGlowSlot, 5> effects;
};
// The [model <n>] blocks of an eq_item_model_overrides.txt. Each problem adds a message ("line 3: ...") to `problems`; a
// block with a value that does not read, or from kFirstExtraItemModel up without an m2model, is left out, and an
// unknown key or another kind of block is warned about and skipped.
std::vector<EqItemModelOverride> parse_eq_item_model_overrides(std::string_view text,
                                                     std::vector<std::string>* problems = nullptr);

std::optional<ExtraItemModel> m2_item_model(std::uint32_t number);
bool m2_has_item_model(std::uint32_t number);
std::optional<std::vector<std::byte>> m2_item_file(std::string_view name);
HeldKind m2_held_kind(std::uint32_t number);

// The zone hook (assets/zone_hooks.h): adds placements.txt's objects to `zone`, then gives it the BLP textures its
// drawn objects name and its archives lack. Any problem is logged; the zone loads either way.
void m2_zone_hook(Zone& zone);

// Registers the two loaders, the zone hook and the item model source; once, any number of calls. False when a list
// was full.
bool register_m2_models();

} // namespace hailstone::assets
