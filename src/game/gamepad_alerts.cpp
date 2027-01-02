#include "game/gamepad_alerts.h"

#include <iterator>

namespace hailstone::game {

namespace {

constexpr std::size_t index(PadAlert kind) { return static_cast<std::size_t>(kind); }

struct Pattern {
    PadPreset first; // least inclusive named preset that enables this event
    int priority, cooldown_ms;
    float low, high;
    int duration_ms, pulses = 1, gap_ms = 0;
};

// Indexed by PadAlert. Short rhythms stay distinguishable when a device combines both channels.
using enum PadPreset;
constexpr Pattern patterns[] = {
    {Essential, 5, 3000, .85f, .65f, 135, 2, 100}, // Health
    {Immersive, 3, 5000, .24f, .30f,  80, 2, 120}, // Mana
    {Balanced,  4,  800, .30f, .80f, 110},         // Interrupt
    {Immersive, 3, 1200, .12f, .30f,  75},         // Fizzle
    {Essential, 5, 2000, .75f, .40f, 330},         // CrowdControl
    {Balanced,  4,  500, .50f, .40f, 150},         // Attacked
    {Balanced,  2, 3000, .25f, .35f,  85, 2, 110}, // GroupInvite
    {Balanced,  2, 3000, .25f, .35f,  85, 2, 110}, // RaidInvite
    {Immersive, 2, 5000, .18f, .28f,  95},         // Tell
    {Balanced,  3, 3000, .45f, .40f, 100, 3, 100}, // Resurrection
    {Balanced,  1, 3000, .65f, .60f, 130, 3,  80}, // Level
    {Immersive, 1, 3000, .35f, .45f, 100, 2,  65}, // Achievement
    {Immersive, 1, 2000, .50f, .35f, 135, 2, 140}, // RareLoot
    {Immersive, 3, 5000, .30f, .25f, 105, 2, 165}, // GroupHealth
    {Immersive, 1, 1000, .22f, .44f, 110},         // Fishing
};
static_assert(std::size(patterns) == kPadAlerts);

} // namespace

PadAlertSettings::PadAlertSettings() {
    strengths.fill(100);
    for (std::size_t i = 0; i < kPadAlerts; ++i) custom[i] = patterns[i].first <= Balanced;
}

bool PadAlertSettings::enabled(std::size_t i) const {
    return preset == Custom ? custom[i] : preset >= patterns[i].first;
}

void PadAlertSettings::customize() {
    if (preset == Custom) return;
    for (std::size_t i = 0; i < kPadAlerts; ++i) custom[i] = enabled(i);
    preset = Custom;
}

bool PadAlerts::Threshold::crossed(int percent, int limit) {
    if (percent < 0) {
        valid = false;
        return false;
    }
    const bool alert = valid && armed && percent <= limit;
    if (!valid || alert) armed = percent > limit;
    if (percent >= limit + 5) armed = true;
    valid = true;
    return alert;
}

std::optional<PadPulse> PadAlerts::update(const PadAlertSnapshot& frame, const PadAlertSettings& settings,
                                          std::uint64_t now_ms) {
    PadEvents events = frame.events;
    // A pending low-health pulse must not mask a resurrection offer on the frame the player dies.
    if (frame.dead) {
        for (const auto kind : {PadAlert::Health, PadAlert::Mana, PadAlert::Interrupt, PadAlert::Fizzle,
                                PadAlert::CrowdControl, PadAlert::Attacked, PadAlert::GroupHealth}) {
            events.reset(index(kind));
            if (playing_ == kind) cancel_pattern();
        }
    }
    if (health_.crossed(frame.dead ? -1 : frame.health, settings.hp)) events.set(index(PadAlert::Health));
    if (mana_.crossed(frame.dead ? -1 : frame.mana, settings.mana)) events.set(index(PadAlert::Mana));
    if (sampled_ && !controlled_ && frame.crowd_control && !frame.dead) events.set(index(PadAlert::CrowdControl));
    controlled_ = frame.crowd_control;
    sampled_ = !frame.dead;
    if (events[index(PadAlert::Attacked)]) {
        if (now_ms < next_attack_ || frame.dead) events.reset(index(PadAlert::Attacked));
        next_attack_ = now_ms + 8000;
    }

    // A change in group order must not look like one member losing another's health.
    std::array<Member, 5> next{};
    for (std::size_t i = 0; i < frame.group.size(); ++i) {
        const auto& member = frame.group[i];
        if (!member.id || frame.dead) continue;
        next[i].id = member.id;
        for (const auto& old : members_)
            if (old.id == member.id) next[i].hp = old.hp;
        if (next[i].hp.crossed(member.health, settings.hp)) events.set(index(PadAlert::GroupHealth));
    }
    members_ = next;

    // SDL replaces an effect on every call. Reserve the gaps too and discard superseded events rather than
    // delivering stale notifications once the more urgent pattern finishes.
    if (playing_ != PadAlert::Count) {
        const auto& p = patterns[index(playing_)];
        const int total = p.pulses * (p.duration_ms + p.gap_ms) - p.gap_ms;
        if (now_ms - started_ >= static_cast<std::uint64_t>(total)) cancel_pattern();
    }
    if (events.any()) {
        for (std::size_t i = 0; i < kPadAlerts; ++i) {
            if (!events[i] || !settings.enabled(i) || !settings.strengths[i] || now_ms < cooldown_[i]) continue;
            if (playing_ != PadAlert::Count && patterns[i].priority <= patterns[index(playing_)].priority) continue;
            playing_ = static_cast<PadAlert>(i);
            started_ = now_ms;
            sent_ = 0;
        }
    }
    if (playing_ == PadAlert::Count) return std::nullopt;
    const auto i = index(playing_);
    const auto& p = patterns[i];
    const auto period = static_cast<std::uint64_t>(p.duration_ms + p.gap_ms);
    const auto elapsed = now_ms - started_;
    const int pulse = static_cast<int>(elapsed / period);
    const int remaining = p.duration_ms - static_cast<int>(elapsed % period);
    if (pulse < sent_ || remaining <= 0) return std::nullopt;
    if (!sent_) cooldown_[i] = now_ms + static_cast<std::uint64_t>(p.cooldown_ms);
    sent_ = pulse + 1;
    float scale = static_cast<float>(settings.strengths[i]) / 100.0f;
    if (playing_ == PadAlert::Level) scale *= static_cast<float>(sent_) / static_cast<float>(p.pulses);
    return PadPulse{p.low * scale, p.high * scale, remaining};
}

} // namespace hailstone::game
