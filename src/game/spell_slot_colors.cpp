#include "game/spell_slot_colors.h"

#include <format>

namespace hailstone::game {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

} // namespace

std::string stml_colored(std::uint32_t argb, std::string_view stml) {
    return std::format("<C \"#{:06X}\">{}</C>", argb & 0xffffff, stml);
}

std::string stml_slot_line(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 64);
    std::size_t i = 0;
    // "Slot N:"
    if (s.starts_with("Slot ")) {
        std::size_t j = 5;
        while (j < s.size() && digit(s[j])) ++j;
        if (j > 5 && j < s.size() && s[j] == ':') {
            out += stml_colored(kSlotLabelColor, s.substr(0, j + 1));
            i = j + 1;
        }
    }
    while (i < s.size()) {
        const char c = s[i];
        if (c == '&' || c == '<') { // an entity or a tag, as it is
            const auto end = s.find(c == '&' ? ';' : '>', i);
            const std::size_t stop = end == std::string_view::npos ? s.size() : end + 1;
            out += s.substr(i, stop - i);
            i = stop;
            continue;
        }
        const bool after_word = i > 0 && (letter(s[i - 1]) || digit(s[i - 1]));
        const bool sign = (c == '+' || c == '-') && i + 1 < s.size() && digit(s[i + 1]);
        if (!after_word && (digit(c) || sign)) {
            std::size_t j = i + 1;
            while (j < s.size() &&
                   (digit(s[j]) || ((s[j] == '.' || s[j] == ',') && j + 1 < s.size() && digit(s[j + 1]))))
                ++j;
            if (j < s.size() && s[j] == '%') ++j;
            if (j < s.size() && letter(s[j])) { // part of a word ("2H", "3rd"): as it is
                out += s.substr(i, j - i);
            } else {
                out += stml_colored(kSlotNumberColor, s.substr(i, j - i));
            }
            i = j;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

std::string stml_leading_label(std::string_view s) {
    constexpr std::size_t kMaxLabel = 32;
    for (std::size_t i = 0; i < s.size() && i <= kMaxLabel; ++i) {
        const char c = s[i];
        if (c == ':') return i == 0 ? std::string(s) : stml_colored(kSlotLabelColor, s.substr(0, i + 1)) + std::string(s.substr(i + 1));
        if (!(letter(c) || digit(c) || c == ' ' || c == '/' || c == '-' || c == '.')) break;
    }
    return std::string(s);
}

std::string stml_label_line(std::string_view label, std::string_view value, std::uint32_t value_color,
                            std::uint32_t label_color) {
    std::string out = stml_colored(label_color, label);
    out += ' ';
    out += value_color ? stml_colored(value_color, value) : std::string(value);
    return out;
}

} // namespace hailstone::game
