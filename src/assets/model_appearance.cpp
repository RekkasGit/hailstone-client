#include "assets/model_appearance.h"

#include <algorithm>
#include <iterator>

#include "assets/appearance_data.h"
#include "assets/item_model_hooks.h"

namespace hailstone::game {

bool appearance_new_armor_filtered(const Appearance& a, std::uint32_t filter) {
    return (filter & a.new_armor_bits) == 0;
}

void resolve_new_armor_filter(Appearance& a, std::uint32_t filter) {
    a.new_armor_bits = appearance_new_armor_filtered(a, filter) ? 0 : kNewArmorAllBits;
}

std::uint32_t effective_material(const Appearance& a, int slot) {
    if (slot < 0 || slot > kSlotFeet) return 0;
    if (a.texture != kNoTexture) return slot == kSlotHead ? a.helm : a.texture;
    auto s = static_cast<std::size_t>(slot);
    if (slot == kSlotHead) {
        if (!a.show_helm) return 0;
        // SwapHead: material 7 is drawn as 2 on old (non new-style) models
        // (3 for Iksar, which this function cannot tell).
        return a.material[0] == 7 ? 2 : a.material[0];
    }
    if ((slot == kSlotArms || slot == kSlotWrists) && is_robe(a.material[kSlotChest])) return a.material[kSlotChest];
    return a.material[s];
}

LuclinSlotDress luclin_slot_dress(const Appearance& a, std::uint32_t race, int slot, bool filtered,
                                  std::int32_t chest_drawn, std::uint32_t chest_tint) {
    LuclinSlotDress d;
    if (slot < kSlotChest || slot > kSlotFeet) return d;
    const bool sleeve = slot == kSlotArms || slot == kSlotWrists || (slot == kSlotLegs && race == 330);
    if (sleeve && chest_drawn >= 0 && is_robe(static_cast<std::uint32_t>(chest_drawn))) {
        d.material = static_cast<std::uint32_t>(chest_drawn);
        d.tint = chest_tint;
        d.no_tint = a.hero_forge[kSlotChest] != 0 && !filtered;
        d.from_chest = true;
        return d;
    }
    const auto s = static_cast<std::size_t>(slot);
    d.no_tint = a.hero_forge[s] != 0 && !filtered;
    d.material = d.no_tint ? a.new_armor_type[s] : a.material[s];
    d.tint = a.tint[s];
    return d;
}

namespace {

    // The head material a race's 0xf0 helm becomes, by gender, in the order of
    // the male ids. The Barbarian (2) takes 0x219 / 0x212 for 0xf0 and 0xf1.
    struct RaceHelm {
        std::uint32_t race;
        std::uint32_t male;
        std::uint32_t female;
    };
    constexpr RaceHelm kRaceHelms[] = {
        {6, 0x221, 0x21c},  {8, 0x22d, 0x226},   {4, 0x235, 0x231},  {3, 0x23f, 0x23a},
        {12, 0x249, 0x244}, {7, 0x253, 0x24e},   {5, 0x25d, 0x258},  {11, 0x267, 0x262},
        {1, 0x273, 0x26c},  {128, 0x27b, 0x276}, {10, 0x285, 0x280}, {9, 0x28f, 0x28a},
    };

} // namespace

std::uint32_t map_head_material(std::uint32_t race, std::uint8_t gender, std::uint32_t id) {
    if (id != 0xf0 && id != 0xf1) return id;
    const bool female = gender != 0;
    if (race == 2) return female ? 0x212 : 0x219;
    for (const RaceHelm& helm : kRaceHelms) {
        if (helm.race != race) continue;
        if (id == 0xf0) return female ? helm.female : helm.male;
        // 0xf1: the Ogre (10) has a helm of its own; the other races take 3.
        return race == 10 ? (female ? 0x281u : 0x286u) : 3u;
    }
    return id;
}

HeadModel head_model(std::uint32_t race, std::uint8_t gender, std::uint32_t material, std::uint32_t hero_forge) {
    if (race == 130) { // Vah Shir: helmets are items (IT<n>), else none ("0")
        std::uint32_t m = material;
        bool item;
        if (m > 0x297) {
            item = m >= 0x29a && m <= 0x29c;
        }
        else if (m >= 0x295) {
            item = true;
        }
        else if (m != 0 && (m <= 3 || m == 0xf0)) {
            if (m == 0xf0) m = 3;
            m += gender == 1 ? 0x294 : 0x299;
            item = true;
        }
        else {
            item = false;
        }
        return { 0, item ? m : 0 };
    }
    std::uint32_t v = material;
    bool mapped = false;
    if (v - 0xf0 <= 0xf) {
        v = map_head_material(race, gender, v);
        mapped = true;
    }
    if (v == 7) v = race == 128 ? 3 : 2;
    if (v >= 0xf0 && mapped) return { 0, v }; // IT<v> on the head point, head HE00
    // A material above 0xf1 not mapped names the head by the record's +0x10.
    return { v > 0xf1 ? hero_forge : v, 0 };
}

bool is_shield_model(std::uint32_t m, const ActorTagTable* tags) {
    // An extension's item model that says how it is held (assets/item_model_hooks.h; not the original's).
    if (const assets::HeldKind k = assets::extra_held_kind(m); k != assets::HeldKind::Default)
        return k == assets::HeldKind::Shield;
    if (tags && tags->loaded()) return tags->is_shield(m);

    return is_stock_shield_model(m);
}

bool is_stock_shield_model(std::uint32_t m) {
    if (m - 200u <= 28u || m - 11001u <= 19u || m - 10530u <= 14u || m - 10664u <= 7u) return true;
    if (m >= 11496u && m <= 11497u) return true;
    static constexpr std::uint32_t kSingles[] = { 10691, 10729, 10730, 67367, 10738, 10754, 10772, 10775, 10781,
                                                 10790, 10826, 10827, 10832, 10833, 10849, 10850, 10857, 10858,
                                                 11356, 11364, 11372, 11391, 11399, 14000, 11443 };
    return std::find(std::begin(kSingles), std::end(kSingles), m) != std::end(kSingles);
}

} // namespace hailstone::game
