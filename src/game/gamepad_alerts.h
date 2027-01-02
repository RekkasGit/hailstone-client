#pragma once

// Gameplay vibration is a client extension. The input is a frame of player-visible state and one-shot events,
// independent of UI refreshes, sound playback and controller hardware.
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace hailstone::game {

enum class PadAlert : std::uint8_t {
    Health, Mana, Interrupt, Fizzle, CrowdControl, Attacked, GroupInvite, RaidInvite, Tell, Resurrection,
    Level, Achievement, RareLoot, GroupHealth, Fishing, Count
};
constexpr std::size_t kPadAlerts = static_cast<std::size_t>(PadAlert::Count);
using PadEvents = std::bitset<kPadAlerts>;

struct PadGroupHealth {
    std::uint32_t id = 0;
    int health = -1;
};

struct PadAlertSnapshot {
    bool ready = false;
    bool dead = false;
    bool crowd_control = false;
    int health = -1;
    int mana = -1;
    std::array<PadGroupHealth, 5> group{};
    PadEvents events;
};

enum class PadPreset { Disabled, Essential, Balanced, Immersive, Custom };

struct PadAlertSettings {
    PadPreset preset = PadPreset::Disabled;
    int intensity = 100;
    int hp = 25;
    int mana = 20;
    PadEvents custom;
    std::array<int, kPadAlerts> strengths;

    PadAlertSettings();
    bool enabled(std::size_t i) const;
    // Editing a named preset starts with its current choices. Switching presets preserves the custom selection.
    void customize();
};

struct PadPulse {
    float low = 0, high = 0;
    int ms = 0;
};

class PadAlerts {
public:
    // The caller resets on game or device changes. A pulse expires in SDL. Avoid replaying late pulses after a stall.
    std::optional<PadPulse> update(const PadAlertSnapshot& frame, const PadAlertSettings& settings,
                                   std::uint64_t now_ms);
    void cancel_pattern() { playing_ = PadAlert::Count; }

private:
    struct Threshold {
        bool valid = false, armed = false;
        bool crossed(int percent, int limit);
    };
    struct Member {
        std::uint32_t id = 0;
        Threshold hp;
    };
    Threshold health_, mana_;
    std::array<Member, 5> members_{};
    bool sampled_ = false, controlled_ = false;
    std::uint64_t next_attack_ = 0;
    std::array<std::uint64_t, kPadAlerts> cooldown_{};
    PadAlert playing_ = PadAlert::Count;
    std::uint64_t started_ = 0;
    int sent_ = 0;
};

} // namespace hailstone::game
