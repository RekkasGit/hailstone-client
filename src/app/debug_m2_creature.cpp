#include "app/debug_m2_creature.h"

#include <charconv>
#include <cmath>
#include <system_error>
#include <vector>

#include "core/float_chars.h"

namespace hailstone::app {

namespace {

constexpr std::string_view kUsage =
    "usage: /debug_m2_creature_change <creaturedisplay> [scale], or /debug_m2_creature_change off";

std::vector<std::string_view> words_of(std::string_view s) {
    std::vector<std::string_view> out;
    for (std::size_t at = 0; at < s.size();) {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
        std::size_t end = at;
        while (end < s.size() && s[end] != ' ' && s[end] != '\t') ++end;
        if (end > at) out.push_back(s.substr(at, end - at));
        at = end;
    }
    return out;
}

} // namespace

std::optional<CreatureChange> parse_creature_change(std::string_view args, std::string* error) {
    auto fail = [&](std::string why) -> std::optional<CreatureChange> {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    const auto words = words_of(args);
    if (words.empty() || words.size() > 2) return fail(std::string(kUsage));
    CreatureChange c;
    if (words.size() == 1 && (words[0] == "off" || words[0] == "OFF" || words[0] == "Off")) {
        c.off = true;
        return c;
    }
    const std::string_view d = words[0];
    const auto [end, ec] = std::from_chars(d.data(), d.data() + d.size(), c.display);
    if (ec != std::errc{} || end != d.data() + d.size() || c.display < 1)
        return fail("the creaturedisplay is a CreatureDisplayInfo row, 1 or more (race_visuals.txt lists them)");
    if (words.size() == 2) {
        const std::string_view s = words[1];
        const auto [send, sec] = float_from_chars(s.data(), s.data() + s.size(), c.scale);
        if (sec != std::errc{} || send != s.data() + s.size() || !std::isfinite(c.scale) || c.scale <= 0.0f)
            return fail("the scale is a number above 0");
    }
    return c;
}

} // namespace hailstone::app
