#include "app/hs_settings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <span>

#include "core/ascii_case.h"
#include "core/float_chars.h"

namespace hailstone::app {
namespace {

constexpr std::string_view kLightingWords[] = {"Classic", "Smooth", "Modern"}; // render::LightingMode
constexpr std::string_view kShadowWords[] = {"Off", "Low", "Medium", "High"};

struct HsSetting {
    enum class Kind { Words, Named, Number };
    std::string_view name;   // as it is typed and listed
    std::string_view option; // the client option it sets
    std::string_view label;
    Kind kind = Kind::Number;
    std::span<const std::string_view> words = {}; // Words: the option's values, from 0
    // Named: the option's own choices (option_choices), the last of them Custom, which shows and cannot be asked for.
    // Number: the value shown is at_zero + the option x per_step, from `least` to `most`.
    double least = 0, most = 0, at_zero = 0, per_step = 1;
    int decimals = 0;
    std::string_view unit = {};
    bool says_itself = false; // setting it already prints a line (ClientApp::lighting_command)
};

constexpr HsSetting kHsSettings[] = {
    {.name = "light_tweak", .option = "light_tweaks", .label = "Light tweak", .kind = HsSetting::Kind::Named},
    {.name = "lighting", .option = "lighting", .label = "Lighting", .kind = HsSetting::Kind::Words,
     .words = kLightingWords, .says_itself = true},
    {.name = "shadows", .option = "shadows", .label = "Shadows", .kind = HsSetting::Kind::Words, .words = kShadowWords},
    {.name = "view_distance", .option = "view_distance", .label = "View distance", .least = 1, .most = 6, .at_zero = 1,
     .per_step = 0.25, .decimals = 2, .unit = "x"},
    {.name = "grass_tweaks", .option = "grass_tweaks", .label = "Grass preset", .kind = HsSetting::Kind::Named},
    {.name = "render_scale", .option = "render_scale", .label = "Render scale", .least = 33, .most = 100, .unit = "%"},
    {.name = "max_camera_distance", .option = "max_camera_distance", .label = "Max camera zoom", .least = 10,
     .most = 250, .unit = " units"},
};

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// A name as it is compared: lower case, no underscores, no "display.", and a "tweak" for "tweaks".
std::string plain_name(std::string_view name) {
    std::string out;
    for (const char c : name)
        if (c != '_') out += ascii_lower(c);
    if (out.starts_with("display.")) out.erase(0, 8);
    if (out.ends_with("tweaks")) out.pop_back();
    return out;
}

const HsSetting* find_setting(std::string_view name) {
    const auto it = std::ranges::find(kHsSettings, plain_name(name), [](const HsSetting& s) { return plain_name(s.name); });
    return it == std::end(kHsSettings) ? nullptr : &*it;
}

std::string number_text(const HsSetting& s, double shown) {
    return std::format("{:.{}f}{}", shown, s.decimals, s.unit);
}

std::vector<std::string> words_of(const HsSetting& s, const HsSettingHost& host) {
    if (s.kind == HsSetting::Kind::Named) return host.choices(s.option);
    return {s.words.begin(), s.words.end()};
}

std::string value_text(const HsSetting& s, int value, const std::vector<std::string>& words) {
    if (s.kind == HsSetting::Kind::Number) return number_text(s, s.at_zero + value * s.per_step);
    return value >= 0 && static_cast<std::size_t>(value) < words.size() ? words[static_cast<std::size_t>(value)] : "?";
}

// What the setting takes: "33% to 100%", or its words ("Off, Low, Medium, High").
std::string takes(const HsSetting& s, const std::vector<std::string>& words) {
    if (s.kind == HsSetting::Kind::Number) return number_text(s, s.least) + " to " + number_text(s, s.most);
    std::string out;
    const std::size_t count = words.size() - (s.kind == HsSetting::Kind::Named && !words.empty() ? 1 : 0);
    for (std::size_t i = 0; i < count; ++i) out += (i ? ", " : "") + words[i];
    return out;
}

// The option's value for `text`, none for one the setting does not take.
std::optional<int> value_of(const HsSetting& s, std::string_view text, const std::vector<std::string>& words) {
    if (s.kind != HsSetting::Kind::Number) {
        const std::size_t count = words.size() - (s.kind == HsSetting::Kind::Named && !words.empty() ? 1 : 0);
        for (std::size_t i = 0; i < count; ++i)
            if (iequals(words[i], text)) return static_cast<int>(i);
        return std::nullopt;
    }
    // The unit may follow the number ("2.5x", "75 %").
    if (const auto unit = trimmed(s.unit); iends_with(text, unit)) text = trimmed(text.substr(0, text.size() - unit.size()));
    double number = 0;
    const auto r = float_from_chars(text.data(), text.data() + text.size(), number);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size()) return std::nullopt;
    if (!(number >= s.least && number <= s.most)) return std::nullopt; // (NaN too)
    return static_cast<int>(std::lround((number - s.at_zero) / s.per_step));
}

std::string list_line() {
    std::string out = "Settings: ";
    bool first = true;
    for (const HsSetting& s : kHsSettings) {
        if (!first) out += ", ";
        out += s.name;
        first = false;
    }
    return out + ".";
}

} // namespace

std::string hssetting_value(std::string_view text) {
    text = trimmed(text);
    if (text.empty() || text.front() != '"') return std::string(text);
    text.remove_prefix(1);
    const std::size_t end = text.find('"');
    if (end == text.npos) return std::string(trimmed(text)); // (the closing quote left out)
    if (!trimmed(text.substr(end + 1)).empty()) return {};
    return std::string(trimmed(text.substr(0, end)));
}

std::vector<std::string> run_hssetting(std::string_view args, const HsSettingHost& host) {
    args = trimmed(args);
    if (args.empty()) return {"Usage: /hssetting <name> [value]. With no value it shows the one now.", list_line()};
    const std::string_view name = args.substr(0, args.find_first_of(" \t"));
    const std::string_view rest = trimmed(args.substr(name.size()));
    const HsSetting* s = find_setting(name);
    if (!s) return {std::format("There is no setting named \"{}\".", name), list_line()};
    const auto now = host.get(s->option);
    if (!now) return {std::format("{} cannot be set here.", s->label)};
    const auto words = words_of(*s, host);
    if (rest.empty())
        return {std::format("{}: {}. It takes: {}.", s->label, value_text(*s, *now, words), takes(*s, words))};
    const std::string text = hssetting_value(rest);
    const auto value = value_of(*s, text, words);
    if (!value) return {std::format("{} does not take \"{}\". It takes: {}.", s->label, text, takes(*s, words))};
    host.set(s->option, *value);
    if (s->says_itself) return {};
    std::vector<std::string> lines{
        std::format("{}: {}.", s->label, value_text(*s, host.get(s->option).value_or(*value), words))};
    // What the player would look for and not see.
    if (s->option == "light_tweaks" && host.get("lighting").value_or(2) != 2)
        lines.push_back("Most of it shows in modern lighting only (/hssetting lighting modern).");
    if (s->option == "render_scale" && *value < 100 && host.get("upscaler").value_or(1) == 0)
        lines.push_back("It does nothing while the upscaler is off (Options > Graphics & Display > Graphics).");
    return lines;
}

} // namespace hailstone::app
