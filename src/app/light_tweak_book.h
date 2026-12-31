#pragma once

// Light Tweaks by name (docs/graphics.md "Light tweaks"): Hailstone's presets (app/light_tweaks.h) and the player's own,
// each the light sliders as they were when the player gave them a name. The player's are in hailstone.ini for every
// character, a key each (light_tweaks.<the name's bytes>), so two clients that each add one keep both.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/light_tweaks.h"
#include "core/config.h"

namespace hailstone::app {

// The most the player can keep, and the longest name in bytes.
inline constexpr std::size_t kMaxOwnLightTweaks = 50, kMaxLightTweakName = 32;

// Why `name` (spaces around it aside) cannot name a tweak of the player's; empty when it can.
std::string light_tweak_name_error(std::string_view name);

class LightTweakBook {
public:
    // The player's own from hailstone.ini. The one chosen stays chosen.
    void load(const Config& config);
    // The dropdown's entries: Hailstone's presets, the player's own by name, then Custom.
    std::vector<std::string> names() const;
    std::size_t own_count() const { return own_.size(); }
    // The entry that shows for `now`: the one chosen last while its values are these, else the first with them, else
    // Custom (names().size() - 1).
    std::size_t entry(const LightTweaks& now) const;
    // An entry's values; none for Custom or past it.
    std::optional<LightTweaks> values(std::size_t entry) const;
    // The entry of that name, in any case; Custom is none.
    std::optional<std::size_t> find(std::string_view name) const;
    // Entry `entry` was chosen: of two with the same values, it is the one that shows.
    void choose(std::size_t entry);
    // Keeps `values` as `name`, in place of one of that name, and chooses it. Why not, or empty when kept.
    std::string save(Config& config, std::string_view name, const LightTweaks& values);
    // Takes one of the player's own away; false for any other name.
    bool remove(Config& config, std::string_view name);

private:
    struct Named {
        std::string name;
        LightTweaks values;
    };
    std::vector<Named> own_; // by name, whatever its case
    std::string chosen_;     // the name of the entry chosen last
    std::string_view name_of(std::size_t entry) const;
};

} // namespace hailstone::app
