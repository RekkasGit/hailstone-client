#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>

// What the in-game HUD shows may have changed: counters a source bumps when its state changes, and a cached Lua
// window compares with the values it last drew with (ui/lua/window_replay.h, docs/dev-ui.md "UI refresh rate").
// A bump never says what changed, only that a window reading this kind of state should draw again.
namespace hailstone::core::ui_revision {

enum class Source : std::uint8_t {
    Game,   // a game packet other than movement, a packet sent, a chat line
    Motion, // a spawn's or the player's movement
    Ui,     // a script call that acts (a click, an option, a setting)
    Count
};

namespace detail {
inline std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(Source::Count)> g_revisions{};
inline std::atomic<std::int64_t> g_refresh_by{std::numeric_limits<std::int64_t>::max()}; // steady clock ticks
}

inline void bump(Source source) {
    detail::g_revisions[static_cast<std::size_t>(source)].fetch_add(1, std::memory_order_relaxed);
}

inline std::uint64_t get(Source source) {
    return detail::g_revisions[static_cast<std::size_t>(source)].load(std::memory_order_relaxed);
}

// A plugin keeping its windows as drawn (ImGui's skip-refresh) asks for a HUD repaint no later than `by`, when its
// kept drawing is due to change (PluginHostApi::request_ui_refresh): a routine refresh the HUD would skip, because
// nothing changed, paints then. The earliest request wins; any thread.
inline void request_refresh_by(std::chrono::steady_clock::time_point by) {
    const std::int64_t ticks = by.time_since_epoch().count();
    std::int64_t current = detail::g_refresh_by.load(std::memory_order_relaxed);
    while (ticks < current && !detail::g_refresh_by.compare_exchange_weak(current, ticks, std::memory_order_relaxed)) {
    }
}

inline bool refresh_due(std::chrono::steady_clock::time_point now) {
    return detail::g_refresh_by.load(std::memory_order_relaxed) <= now.time_since_epoch().count();
}

// The HUD painted at `now`: once the earliest request is due, every request is met (only the earliest is kept: a
// plugin asks again, after each of its draws, for the next).
inline void refresh_done(std::chrono::steady_clock::time_point now) {
    std::int64_t current = detail::g_refresh_by.load(std::memory_order_relaxed);
    while (current <= now.time_since_epoch().count() &&
           !detail::g_refresh_by.compare_exchange_weak(current, std::numeric_limits<std::int64_t>::max(),
                                                      std::memory_order_relaxed)) {
    }
}

} // namespace hailstone::core::ui_revision
