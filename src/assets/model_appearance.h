// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// The model's visible equipment and dressing rules, shared by character assets and game spawns.

#include <array>
#include <cstdint>
#include <optional>

#include "core/banner_appearance.h"

namespace hailstone::game {

class ActorTagTable; // assets/appearance_data.h

// Visible equipment slots (WearChange / spawn order).
enum EquipSlot : std::uint8_t {
    kSlotHead = 0,
    kSlotChest = 1,
    kSlotArms = 2,
    kSlotWrists = 3,
    kSlotHands = 4,
    kSlotLegs = 5,
    kSlotFeet = 6,
    kSlotPrimary = 7,
    kSlotSecondary = 8,
};
inline constexpr std::uint8_t kNoTexture = 0xff; // Appearance::texture: per-slot armour

// Appearance::new_armor_bits for a spawn whose kind is not known: the player (8) or the NPC (0x10) bit of
// ActorNewArmorFilter shows its hero's forge armour.
inline constexpr std::uint8_t kNewArmorUnknownKind = 0x18;
// What a spawn looks like (spawn packet, OP_WearChange, OP_Illusion). Slots
// are the nine visible ones: 0 head, 1 chest, 2 arms, 3 wrists, 4 hands,
// 5 legs, 6 feet, 7 primary, 8 secondary (assets/model_appearance.h).
struct Appearance {
	// TextureType: 0xff = per-slot armour (always for PC-model races, whose
	// TextureType the client folds into slots 1-6), else the NPC body texture.
	std::uint8_t texture = 0xff;
	std::uint8_t helm = 0; // HeadType: NPC head variant
	// Spawn bitfield bit 23: PC-model races show their head armour only
	// with it set (PlayerClient::SwapHead returns early otherwise).
	bool show_helm = true;
	std::uint8_t face = 0;
	std::uint8_t hair_style = 0, hair_color = 0, beard = 0, beard_color = 0;
	std::uint8_t eye_color1 = 0, eye_color2 = 0;
	std::uint32_t drakkin_heritage = 0, drakkin_tattoo = 0, drakkin_details = 0;
	// Per slot: armour material (slots 0-6) or item model number IT<n>
	// (slots 7, 8), and the tint 0xAARRGGBB (a zero high byte = untinted).
	std::array<std::uint32_t, 9> material{};
	// The rest of the five-word armour record (ArmorProperties: type, variation, material, newArmorID,
	// newArmorType; EQEmu's Texture_Struct Material, Unknown1, EliteMaterial, HeroForgeModel, Material2), kept
	// whole: RefreshEquipSlot @00594e50 hands the wire's record to PlayerClient_SetActorEquipmentSlot
	// @0042e6f0, which stores it as the ActorClient's ArmorProperties (+0x8c) in the same order.
	std::array<std::uint32_t, 9> material_variation{}; // variation (+4)
	std::array<std::uint32_t, 9> elite_material{};     // material (+8): game::ArmorRecord::material2
	std::array<std::uint32_t, 9> tint{};
	std::array<std::uint32_t, 9> hero_forge{};         // newArmorID (+0xc)
	std::array<std::uint32_t, 9> new_armor_type{};     // newArmorType (+0x10)
	// PlayerClient_ApplyNewArmorFilter @0x595de0: the ActorNewArmorFilter bits that show this spawn's hero's
	// forge armour (game::new_armor_bits). A spawn whose kind is not known (character select, previews)
	// has kNewArmorUnknownKind. The renderer collapses the bits to shown or hidden for the active filter
	// (game::resolve_new_armor_filter), so a change the filter does not see rebuilds nothing.
	std::uint8_t new_armor_bits = kNewArmorUnknownKind;
	// NpcTintIndex (spawn +0x51c; OP_SpawnAppearance 39): npct.ini Value<n>
	// tints new-style models (ActorClient_ApplyNpcTint); 0 none.
	std::uint32_t npc_tint = 0;
	// The class (ActorClient +0x14): SwapBodyMaterial's material rules for
	// monks (kind 7).
	std::uint8_t class_id = 0;
	// Whether held models (the head point's item, the primary and the secondary) are hung at all: false for a
	// spawn whose race forbids them (game::drawn_appearance).
	bool held_models = true;
	std::optional<core::BannerAppearance> banner;

	bool operator==(const Appearance&) const = default;
};

inline constexpr std::uint8_t kNewArmorAllBits = 0x1f;
// ActorClient +0x1ac: hero's forge armour is not shown under `filter`.
bool appearance_new_armor_filtered(const Appearance& a, std::uint32_t filter);
// Collapses Appearance::new_armor_bits to what `filter` makes of them (kNewArmorAllBits shown, 0 hidden), so two
// appearances the filter draws alike compare equal and share a dressing.
void resolve_new_armor_filter(Appearance& a, std::uint32_t filter);

// Material numbers. 10..16 on the chest are robes (the arms and wrists then
// show the chest's texture); robe textures are CLK04..CLK10.
inline bool is_robe(std::uint32_t chest_material) { return chest_material >= 10 && chest_material <= 16; }

// The material a body slot (0-6) is drawn with: the slot's own material, the
// chest's for arms and wrists under a robe, else the body texture for NPCs.
// The head is bare unless show_helm (SwapHead @00594210).
std::uint32_t effective_material(const Appearance& a, int slot);

// How PlayerClient::HandleMaterialEx @0x594e50 (RefreshEquipSlot) dresses body slot `slot` (1-6) of a Luclin model.
// With a hero's forge id and the filter clear (`filtered` false) the slot is drawn in its +0x10 new armour type
// (EQEmu sends 0) and untinted; filtered, the id is dropped and the slot keeps its own material and tint. Under a
// robe the arms and wrists, and a Froglok's (330) legs, are dressed with the actor's chest record instead (its
// ActorEquipment.Chest, PlayerClient +0xf44): `chest_drawn`, the material ActorClient::SwapBodyMaterial @0x4099f0
// recorded when it drew the chest (so a forge chest's new armour type, not the material as sent), the chest's
// recorded tint `chest_tint` (ArmorColor[1], +0xf00) and the chest's forge id as the chest's own step left it
// (ArmorSlots_SetNewArmorId @0x58b480: 0 when filtered). The chest must already be dressed.
struct LuclinSlotDress {
    std::uint32_t material = 0;
    std::uint32_t tint = 0;
    bool no_tint = false;
    bool from_chest = false; // dressed with the chest's record (a robe's sleeves)
};
LuclinSlotDress luclin_slot_dress(const Appearance& a, std::uint32_t race, int slot, bool filtered,
                                  std::int32_t chest_drawn, std::uint32_t chest_tint);

// 0x40a5b0 (ActorBase, @0x40a5b0): the head material ids 0xf0 / 0xf1 of
// the old models by the actor's race and gender (female: gender 1): 0xf0 is a
// per-race helm item, 0xf1 the head 3 (Ogres a helm, Barbarians the 0xf0 one);
// any other id, or a race outside 1-12 and 128, stays as it is.
std::uint32_t map_head_material(std::uint32_t race, std::uint8_t gender, std::uint32_t id);

// What PlayerClient::SwapHead @0x594210 puts on an old (classic) model for
// head material `material`: the head mesh
// <code>HE<variant>, plus an item IT<item> held on the head point when
// item != 0. 0xf0..0xff map through map_head_material; a result still
// >= 0xf0 is that item with HE00. 7 is 2 (3 for Iksar). Vah Shir (130) wear
// helmets as items only (1..3 and 0xf0 -> IT0x295.. / IT0x29a..).
struct HeadModel {
    std::uint32_t variant = 0;
    std::uint32_t item = 0;
};
HeadModel head_model(std::uint32_t race, std::uint8_t gender, std::uint32_t material, std::uint32_t hero_forge = 0);

// CDisplay::IsShield @0x489d70: whether a secondary's item model IT<n> is a shield, which PlayerClient::SetHeldModel
// shows on bone slot 5 (<code>SHIELD_POINT_DAG / ARML_SHLD) instead of slot 4 (L_POINT / ARML_WEAP). It asks
// Resources\ActorTagInfo.txt's table (`tags`) when that file loaded, and a model the table does not list as a shield
// is held in the hand. Without the file it falls back to a fixed list of model numbers (is_stock_shield_model).
// Texture names do not count either way.
bool is_shield_model(std::uint32_t item_model, const ActorTagTable* tags);
bool is_stock_shield_model(std::uint32_t item_model);

// PlayerClient_UpdateHoldingAnimation @0x58d780: whether a spawn's holding column (+0x334) is other than 0, which
// on a tunic-point model plays its variant B tracks (assets::CharacterModel::held_aliases). The column is 1..7 when
// either hand's model kind (+0x119c / +0x11a0, 0x489ec0) is set, and a kind is 0 only for no model.
inline bool holds_item(const Appearance& a) {
    return a.material[kSlotPrimary] != 0 || a.material[kSlotSecondary] != 0;
}

} // namespace hailstone::game
