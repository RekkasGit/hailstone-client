#include "app/light_tweak_book.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>

#include "core/ascii_case.h"

namespace hailstone::app {
namespace {

constexpr std::string_view kKeyPrefix = "light_tweaks.";
constexpr std::string_view kCustom = "Custom";

// The sliders in the order the file has them: a new one goes last, and takes its default from a line without it.
constexpr std::array<int LightTweaks::*, 8> kSliders = {
    &LightTweaks::ambient_light,       &LightTweaks::baked_lamp_light,       &LightTweaks::lamp_light_distance,
    &LightTweaks::carried_light,       &LightTweaks::carried_light_reach,    &LightTweaks::carried_light_stacking,
    &LightTweaks::infravision_strength, &LightTweaks::ultravision_strength,
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// The name in lower case as bytes in hex, so that nothing in it (a '=', a space) can end the key.
std::string key_of(std::string_view name) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string key(kKeyPrefix);
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(ascii_lower(c));
        key += digits[byte >> 4];
        key += digits[byte & 15];
    }
    return key;
}

// "40 300 700 90 80 0 10 10 | My cave"
std::string line_of(std::string_view name, const LightTweaks& values) {
    std::string out;
    for (const auto slider : kSliders) out += std::format("{} ", values.*slider);
    out += "| ";
    out += name;
    return out;
}

std::optional<LightTweaks> values_of(std::string_view numbers) {
    LightTweaks out;
    std::size_t n = 0;
    for (numbers = trimmed(numbers); !numbers.empty(); numbers = trimmed(numbers)) {
        const std::string_view word = numbers.substr(0, numbers.find(' '));
        int value = 0;
        const auto r = std::from_chars(word.data(), word.data() + word.size(), value);
        if (r.ec != std::errc{} || r.ptr != word.data() + word.size()) return std::nullopt;
        if (n < kSliders.size()) out.*kSliders[n] = value; // (more: a later version's slider)
        ++n;
        numbers.remove_prefix(word.size());
    }
    if (n == 0) return std::nullopt;
    return out;
}

} // namespace

std::string light_tweak_name_error(std::string_view name) {
    name = trimmed(name);
    if (name.empty()) return "Give it a name.";
    if (name.size() > kMaxLightTweakName)
        return std::format("The name is too long: {} characters at most.", kMaxLightTweakName);
    // ("##" would hide the rest of the name in the UI, and a quote would end it in the command)
    if (name.find("##") != name.npos || name.find('"') != name.npos ||
        std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; }))
        return "The name cannot have quotes or ## in it.";
    if (iequals(name, kCustom) ||
        std::ranges::any_of(kLightTweakPresets, [&](const auto& p) { return iequals(name, p.name); }))
        return std::format("{} is one of Hailstone's own names: choose another.", name);
    return {};
}

void LightTweakBook::load(const Config& config) {
    own_.clear();
    for (const auto& [key, line] : config.entries()) {
        if (!key.starts_with(kKeyPrefix) || own_.size() == kMaxOwnLightTweaks) continue;
        const std::size_t bar = line.find('|');
        if (bar == line.npos) continue;
        const std::string_view name = trimmed(std::string_view(line).substr(bar + 1));
        const auto values = values_of(std::string_view(line).substr(0, bar));
        // (a key that is not its name's could not be replaced or removed)
        if (!values || !light_tweak_name_error(name).empty() || key_of(name) != key) continue;
        own_.push_back({std::string(name), *values});
    }
    std::ranges::sort(own_, [](const Named& a, const Named& b) { return icompare(a.name, b.name) < 0; });
}

std::string_view LightTweakBook::name_of(std::size_t entry) const {
    if (entry < kLightTweakPresets.size()) return kLightTweakPresets[entry].name;
    entry -= kLightTweakPresets.size();
    return entry < own_.size() ? std::string_view(own_[entry].name) : kCustom;
}

std::vector<std::string> LightTweakBook::names() const {
    std::vector<std::string> out;
    for (std::size_t i = 0; i <= kLightTweakPresets.size() + own_.size(); ++i) out.emplace_back(name_of(i));
    return out;
}

std::optional<LightTweaks> LightTweakBook::values(std::size_t entry) const {
    if (entry < kLightTweakPresets.size()) return kLightTweakPresets[entry].values;
    entry -= kLightTweakPresets.size();
    return entry < own_.size() ? std::optional(own_[entry].values) : std::nullopt;
}

std::optional<std::size_t> LightTweakBook::find(std::string_view name) const {
    for (std::size_t i = 0; i < kLightTweakPresets.size() + own_.size(); ++i)
        if (iequals(name_of(i), name)) return i;
    return std::nullopt;
}

std::size_t LightTweakBook::entry(const LightTweaks& now) const {
    if (const auto chosen = find(chosen_); chosen && values(*chosen) == now) return *chosen;
    std::size_t i = 0;
    while (i < kLightTweakPresets.size() + own_.size() && values(i) != now) ++i;
    return i;
}

void LightTweakBook::choose(std::size_t entry) { chosen_ = name_of(entry); }

std::string LightTweakBook::save(Config& config, std::string_view name, const LightTweaks& values) {
    name = trimmed(name);
    if (auto error = light_tweak_name_error(name); !error.empty()) return error;
    if (!find(name) && own_.size() == kMaxOwnLightTweaks)
        return std::format("You have {} already: remove one first.", kMaxOwnLightTweaks);
    config.set(key_of(name), line_of(name, values));
    chosen_ = name;
    load(config);
    return {};
}

bool LightTweakBook::remove(Config& config, std::string_view name) {
    const auto entry = find(trimmed(name));
    if (!entry || *entry < kLightTweakPresets.size()) return false;
    config.erase(key_of(name_of(*entry)));
    load(config);
    return true;
}

} // namespace hailstone::app
