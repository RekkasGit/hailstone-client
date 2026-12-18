#pragma once

namespace hailstone {

// The stock UCS minimum is four attempts per minute, including the player's chat.
// Only a player who knows the server allows more should raise this profile's limit.
inline constexpr int kDefaultAddonUcsPerMinute = 3;
inline constexpr int kMaxAddonUcsPerMinute = 120;

constexpr int normalized_addon_ucs_per_minute(int value) {
    return value >= 0 && value <= kMaxAddonUcsPerMinute ? value : kDefaultAddonUcsPerMinute;
}

} // namespace hailstone
