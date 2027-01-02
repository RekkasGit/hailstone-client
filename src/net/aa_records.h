#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace hailstone::game {

// One effect of a rank (AA_Ability: SPA, base, limit, slot).
struct AltAbilityEffect {
    std::int32_t spa = 0, base = 0, limit = 0, slot = 0;
};

// One rank of an ability, in AltAbility_Unserialize's order (the original's
// object offsets in the comments).
struct AltAbility {
    std::uint32_t id = 0;            // +0x00: the rank id (what the profile and OP_RespondAA list)
    std::uint8_t unknown04 = 1;      // +0x04
    std::int32_t hotkey_sid = -1;    // +0x08: the hotbutton label's dbstr id (upper line)
    std::int32_t hotkey_sid2 = -1;   // +0x0c: (lower line)
    std::int32_t title_sid = -1;     // +0x10: dbstr type 1 (the name; cmd_alternateadv list)
    std::int32_t desc_sid = -1;      // +0x14: dbstr type 4 (the description)
    std::int32_t level_req = 0;      // +0x18
    std::int32_t cost = 0;           // +0x1c
    std::int32_t group = 0;          // +0x20: the ability id all its ranks share (EQEmu "seq")
    std::int32_t rank = 0;           // +0x24: this rank's number, 1 = the first (EQEmu current_level)
    std::vector<std::int32_t> prereq_groups; // +0x28: abilities required (< 0: legacy category points)
    std::vector<std::int32_t> prereq_ranks;  // +0x38: the rank each needs
    std::int32_t type = 0;           // +0x48: the AA window tab (1 general, 2 archetype, 3 class, 4 special, ...)
    std::int32_t spell = -1;         // +0x4c: the spell an activated ability casts
    std::vector<std::int32_t> timers;// +0x54: reuse timer ids (EQEmu sends one: spell_type)
    std::int32_t refresh = 0;        // +0x64: reuse time in seconds
    std::uint32_t classes = 0;       // +0x68: bit (1 << class)
    std::int32_t max_rank = 0;       // +0x6c
    std::int32_t total_cost = 0;     // +0x70: points spent on the ability up to this rank
    std::int32_t prev_id = -1;       // +0x74: the previous rank's id
    std::int32_t next_id = -1;       // +0x78: the next rank's id (-1: last, or charges)
    std::uint8_t unknown50 = 0;      // +0x50
    std::uint8_t grant_only = 0;     // +0x7c: only granted (quests), never trained
    std::uint8_t ignores_level = 0;  // +0x84
    std::uint32_t charges = 0;       // +0x80
    std::int32_t expansion = 0;      // +0x88: bit (expansion - 1) of the account's expansions
    std::int32_t category = 0;       // +0x8c
    std::array<std::uint8_t, 4> flags{}; // +0x90 (monster only), +0x91..+0x93
    std::vector<AltAbilityEffect> effects; // +0x98

    bool monster_only() const { return flags[0] != 0; } // AltAbility_IsMonsterOnly @0x4a1f80
    // AltAbility_IsClassAllowed @0x4a1f50: bit (1 << class) for classes 1..16.
    bool class_allowed(std::uint32_t cls) const;
    bool activated() const { return spell > 0; }
};

// One owned rank (the profile's 300 slots at +0x36a4 / OP_RespondAA). The client keeps
// every owned rank the server lists, with no cap: see kOwnedAbilities.
struct OwnedAbility {
    std::uint32_t id = 0;      // the rank id (0 = empty)
    std::uint32_t value = 0;   // EQEmu: the points spent (OP_RespondAA) or the rank count (profile)
    std::uint32_t charges = 0;
};

inline constexpr int kAATimers = 100;     // PcBase_SetAATimer's bound
// The slots a stock server sends in OP_RespondAA (EQEmu's MAX_PP_AA_ARRAY, the
// original's reader stops there too). Deliberate difference: the client reads
// every slot the packet holds, since some servers send more than 300; the
// packet's size (net/session_codec.h kMaxFragmentedPayload) bounds the list.
inline constexpr int kOwnedAbilities = 300;

} // namespace hailstone::game
