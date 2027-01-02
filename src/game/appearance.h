#pragma once

// Spawn appearance rules that do not depend on the model files: which
// dressing path a spawn uses and how armour updates change it. Sources:
// the original's OP_WearChange handling, EQPlayer::UnSerializeSpawn and
// PlayerClient::ApplyBodyTexture, RefreshEquipSlot and SetHead.

#include <cstdint>
#include <string>

#include "assets/model_appearance.h"
#include "game/world_state.h"
#include "net/player_packets.h"

namespace hailstone::game {

// PlayerZoneClient::LegalPlayerRace @0049deb0: races that wear armour per
// slot (< 13, 128, 130, 330, 522).
bool is_pc_model_race(std::uint32_t race);
// Remote signed HP is unavailable; the server percentage gates living targets.
bool spawn_invisible(const Spawn& viewer, const Spawn& target, std::int32_t see_invisible_rank, bool group_member);

// The marks round an invisible spawn's name (GameConnection::name_invisibility): normal is the original's "(Name)"
// (PlayerClient::SetNameSpriteState @0x58e2d0), undead Hailstone's "[Name]"; both make "([Name])".
struct NameInvisibility {
    bool normal = false;
    bool undead = false;
};

void apply_name_invisibility(std::string& name, NameInvisibility invisibility);

// PlayerClient_ApplyNewArmorFilter @0x595de0 (re/src/game/spawn/armor_filter.cpp): the ActorNewArmorFilter bits
// that show a spawn's hero's forge armour, by its Type (PlayerClient +0x125: 0 PC, 1 NPC, 2+ corpse). An NPC
// has 0x10; a player 8, with 1 when it is the local player, 2 when it is the local player or a group member
// (IsSelfOrGroupMember) and 4 when it is a raid member; a corpse none (its flag stays 1, hero's forge hidden).
std::uint8_t new_armor_bits(std::uint8_t spawn_type, bool local_player, bool group_member, bool raid_member);
// The original Options Display page's hero's forge ("new armor") choices as ActorNewArmorFilter masks, in the
// page's order: None, Me, My Group, My Raid, All PCs, Me + NPCs, Group + NPCs, Raid + NPCs, All. The original's
// table kArmorFilters @0xb39298 (read from the RoF2 eqgame.exe), stored and saved as it is. Bits: 1 self, 2 group,
// 4 raid, 8 every player, 0x10 NPCs; 8 alone covers the narrower player bits, so All PCs is 8 and All is 24.
inline constexpr std::uint32_t kHeroForgeArmorFilters[] = {0u, 1u, 3u, 7u, 8u, 17u, 19u, 23u, 24u};
inline constexpr int kHeroForgeArmorFilterCount = 9;
// Which of the nine a filter is: COptionsWnd::SyncDisplayPage's FilterChoice @0x701a20 takes the entry equal to
// it, else the last (All). Hailstone (an extension) first also matches a filter that draws as one of them (what
// the local player, a group member, a raid member, another player and an NPC each show under it), so a mask an
// earlier build saved (15, 31) or one written by hand still reads as the choice it draws as.
int hero_forge_armor_index(std::uint32_t filter);

// The unserializer's fold (@00591acb): for a PC-model race a TextureType
// >= 0 becomes the material of slots 1-6 and TextureType becomes -1.
void normalize_appearance(Appearance& a, std::uint32_t race);

// The appearance a spawn of `race` is drawn with. A race outside
// is_pc_model_race shows no armour colours (slots 0-6): seen in the RoF2
// client with a player under a skeleton illusion in dyed armour, whose bones
// stay undyed although the server re-sends every slot's tint after
// OP_Illusion. Where the original drops them is not found
// (docs/unknowns.md); SwapBodyMaterial itself has no race rule.
Appearance drawn_appearance(const Appearance& a, std::uint32_t race);

// OP_WearChange. Returns false when the client ignores it: a body
// slot of a spawn with a fixed body texture, or a slot >= 9.
bool apply_wear_change(Appearance& a, std::uint8_t slot, std::uint32_t material, std::uint32_t hero_forge,
                       std::uint32_t tint, std::uint32_t variation = 0, std::uint32_t elite_material = 0,
                       std::uint32_t new_armor_type = 0);

inline bool holds_instrument(const Spawn& s) { return (s.player_state & net::kPlayerStateInstrument) != 0; }

// Hailstone: each hand's item type as the client knows it (Spawn::hand_item_type), for an animation pack's `weapon=`
// rules. kHeldNothing for an empty hand or a shield in the secondary (is_shield_model), kHeldUnknown for a held model
// whose type was not learned for that model, else the EQEmu ItemType (0 1HS, 2 1HP, 3 1HB ...).
inline constexpr std::uint8_t kHeldNothing = 0xfe, kHeldUnknown = 0xff;
inline constexpr std::uint8_t kHeldType1HP = 2; // ItemType 2: one-handed piercing
struct HeldTypes {
    std::uint8_t primary = kHeldNothing, secondary = kHeldNothing;
};
HeldTypes held_types(const Spawn& s, const ActorTagTable* tags);
// Learns a spawn's primary item type from an attack the server sent (OP_Animation): a primary piercing attack (C02)
// is a one-handed piercer. The others leave what is known: C05 is a slashing or a blunt one-hander alike, C03 and C04
// do not tell the two-handed kinds apart by one name, and the secondary's attack (C06) is every kind's.
void learn_held_type_from_attack(Spawn& s, std::uint8_t action);

} // namespace hailstone::game
