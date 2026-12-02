#include "game/qol_options.h"

#include <array>

#include "core/config.h"

namespace hailstone::game {
namespace {

struct Switch {
    std::string_view option; // hs.Option name
    std::string_view key;    // hailstone.ini key
    bool QolOptions::*field;
};

constexpr std::array<Switch, 4> kSwitches{{
    {"qol_npc_level", "qol.npc_level", &QolOptions::npc_level},
    {"qol_npc_class", "qol.npc_class", &QolOptions::npc_class},
    {"qol_map_click_target", "qol.map_click_target", &QolOptions::map_click_target},
    {"qol_map_shift_nav", "qol.map_shift_nav", &QolOptions::map_shift_nav},
}};

} // namespace

QolOptions load_qol_options(const Config& config) {
    QolOptions o;
    for (const auto& s : kSwitches) o.*s.field = config.get_bool(s.key, o.*s.field);
    return o;
}

void store_qol_options(const QolOptions& o, Config& config) {
    for (const auto& s : kSwitches) config.set_bool(s.key, o.*s.field);
}

std::optional<int> qol_option(const QolOptions& o, std::string_view name) {
    for (const auto& s : kSwitches)
        if (name == s.option) return o.*s.field ? 1 : 0;
    return std::nullopt;
}

bool set_qol_option(QolOptions& o, std::string_view name, int value) {
    for (const auto& s : kSwitches) {
        if (name != s.option) continue;
        o.*s.field = value != 0;
        return true;
    }
    return false;
}

} // namespace hailstone::game
