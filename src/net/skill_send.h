#pragma once

#include <cstdint>
#include <vector>

namespace hailstone::game::mechanics {

// EQEmu skill ids (refs/eqemu common/skills.h), the original's skill indexes.
namespace skill {
inline constexpr std::uint32_t kApplyPoison = 6, kBackstab = 8, kBindWound = 9, kBash = 10, kDisarm = 16,
                               kDisarmTraps = 17, kDragonPunch = 21, kEagleStrike = 23, kFeignDeath = 25,
                               kFlyingKick = 26, kForage = 27, kHide = 29, kKick = 30, kMend = 32, kPickLock = 35,
                               kRoundKick = 38, kSafeFall = 39, kSenseHeading = 40, kSneak = 42, kPickPockets = 48,
                               kTigerClaw = 52, kTracking = 53, kFishing = 55, kSenseTraps = 62, kBegging = 67,
                               kIntimidation = 71, kTaunt = 73, kFrenzy = 74, kRemoveTraps = 75, kSlam = 111;
}

// A packet UseSkill sends (the bytes are in net/ability_packets.h).
struct SkillSend {
    enum class Kind : std::uint8_t {
        CombatAbility,   // OP_CombatAbility {target, atk = 100, skill}
        RangedAttack,    // OP_CombatAbility {target, atk = 11, skill} (DoRangedAttack)
        BindWound,       // OP_Bind_Wound {target}
        Unhide,          // OP_SpawnAppearance {me, 3 (invisible), 0}
        StopSneak,       // OP_SpawnAppearance {me, 15 (sneak), 0}
        Disarm,          // OP_Disarm {me, target, skill value, 0xff}
        DisarmTraps, PickLock, SenseTraps, Forage, Mend, SenseHeading, TrackUnknown, Fishing, Hide, Sneak,
        InstillDoubt,    // empty packets
        FeignDeath,      // OP_FeignDeath {me, 0xddf708, 0}
        PickPocket,      // OP_PickPocket {target, me, skill value, 0xff}
        Begging,         // OP_Begging {target, me, skill value, 0xff}
        Taunt,           // OP_Taunt {target}
        RemoveTrap,      // OP_RemoveTrap {target}
        FishAnimation,   // OP_Animation {me, action 5, speed 5}
        LDoNInspect, LDoNOpen, // Send_OP_LDoNInspect / Send_OP_LDoNOpen with their checks (net::GameConnection)
        Reveal,                // Cmd_reveal(0, 0) with its checks
    };
    Kind kind{};
    std::uint32_t target = 0;
    std::uint32_t skill = 0;
    std::uint32_t value = 0; // the skill value (profile skills) for Disarm / PickPocket / Begging
    std::uint32_t source = 0; // the player's spawn id (Disarm / PickPocket / Begging)
    // The bytes UseSkill built itself (game/mechanics/use_skill.h): the wire opcode and the payload after it;
    // `kind` then only names the packet.
    bool raw = false;
    std::uint16_t opcode = 0;
    std::vector<std::uint8_t> payload;
};

} // namespace hailstone::game::mechanics
