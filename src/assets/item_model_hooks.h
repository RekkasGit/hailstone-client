#pragma once

// Item models an extension (core/extensions.h, docs/extensions.md) supplies: a mesh for the item model number
// IT<n> (an item's IDFile, the number the spawn and wear-change packets carry), drawn in a hand, on the ground and in
// the item preview in place of the game's model of that number, or where the game has none. Not the original's.
// Any number may be given one, replacing the game's model of it. Numbers from kFirstExtraItemModel up are left to
// such models alone (docs/m2wmo.md "Item models"): no stock item uses them, so the game's archives are not searched
// for them, and a stock client, or Hailstone without the model, holds nothing.
//
// A source's functions may be called from any thread at once (characters are dressed in the background).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "assets/model.h"

namespace hailstone::assets {

// The first number of the extensions' own range (to 2,147,483,647, docs/m2wmo.md "Item models").
inline constexpr std::uint32_t kFirstExtraItemModel = 1000000000;

// How an item is held, where the game's own rules key on the model number (game::held_type,
// game::is_shield_model). Default: those rules decide.
enum class HeldKind : std::uint8_t { Default, Other, Blade, Shield, Whip };

struct ExtraItemModel {
    // In the item's own space, the grip at the origin, as the game's IT<n> models are (CharacterLibrary::item_mesh).
    // front_ccw: its triangles wind the EQG way.
    Mesh mesh;
};

struct ItemModelSource {
    // The model for IT<number>, or nullopt: the next source, then the game's own archives, answer.
    std::optional<ExtraItemModel> (*find)(std::uint32_t number) = nullptr;
    // A file a model's materials name (a texture), or nullopt. May be null.
    std::optional<std::vector<std::byte>> (*read_file)(std::string_view name) = nullptr;
    // How IT<number> is held; Default when the source has no say. May be null. Called on every hit and swing sound,
    // so it should be cheap.
    HeldKind (*held_kind)(std::uint32_t number) = nullptr;
    // Whether find would give a model for IT<number>, without making a copy of it. May be null (find is asked).
    bool (*has)(std::uint32_t number) = nullptr;
};

// Adds `source` for every later lookup; false when its find is null or 8 are registered.
bool register_item_model_source(const ItemModelSource& source);
std::size_t item_model_source_count();
// For tests that add one of their own: drops those after the first `count` (nothing may look meanwhile).
void truncate_item_model_sources_for_tests(std::size_t count);

// The first source's model for IT<number>, or nullopt. A source that throws is logged and skipped.
std::optional<ExtraItemModel> find_extra_item_model(std::uint32_t number);
// Whether find_extra_item_model would give one.
bool has_extra_item_model(std::uint32_t number);
// The first source's file of that name, or nullopt.
std::optional<std::vector<std::byte>> read_extra_item_file(std::string_view name);
// The first source's kind other than Default, else Default.
HeldKind extra_held_kind(std::uint32_t number);

} // namespace hailstone::assets
