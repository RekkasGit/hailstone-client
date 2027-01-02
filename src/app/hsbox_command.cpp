#include "app/hsbox_command.h"

#include <algorithm>

#include "core/ascii_case.h"

namespace hailstone::app {

namespace {

std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    while (true) {
        const auto start = s.find_first_not_of(" \t");
        if (start == std::string_view::npos) break;
        s.remove_prefix(start);
        const auto end = s.find_first_of(" \t");
        out.push_back(s.substr(0, end));
        if (end == std::string_view::npos) break;
        s.remove_prefix(end);
    }
    return out;
}

// What follows the first word, as typed (a set's name has spaces), without the blanks and quotes round it.
std::string after_first_word(std::string_view s) {
    const auto word = s.find_first_not_of(" \t");
    const auto blank = word == std::string_view::npos ? word : s.find_first_of(" \t", word);
    if (blank == std::string_view::npos) return {};
    s.remove_prefix(blank);
    const auto trim = [&s] {
        const auto from = s.find_first_not_of(" \t");
        s = from == std::string_view::npos ? std::string_view{} : s.substr(from, s.find_last_not_of(" \t") - from + 1);
    };
    trim();
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s = s.substr(1, s.size() - 2);
        trim();
    }
    return std::string(s);
}

} // namespace

HsboxCommand parse_hsbox(std::string_view args) {
    using K = HsboxCommand::Kind;
    const auto w = words(args);
    if (w.empty()) return {};
    if (w.size() == 1 && iequals(w[0], "detach")) return {K::Detach, {}};
    const bool close_all = iequals(w[0], "close-all") || iequals(w[0], "closeall");
    if (close_all || iequals(w[0], "camp-all") || iequals(w[0], "campall")) {
        std::string set = after_first_word(args);
        if (w.size() > 1 && set.empty()) return {}; // ("" in quotes names none: not every one of the picked set)
        return {close_all ? K::CloseAll : K::CampAll, std::move(set)};
    }
    if (w.size() != 2) return {};
    if (iequals(w[0], "attach")) return {K::Attach, std::string(w[1])};
    if (iequals(w[0], "camp")) return {K::Camp, std::string(w[1])};
    if (iequals(w[0], "close")) return {K::Close, std::string(w[1])};
    return {};
}

std::optional<std::size_t> find_box_window(const std::vector<BoxViewRow>& windows, std::string_view name) {
    if (name.empty()) return std::nullopt;
    for (std::size_t i = 0; i < windows.size(); ++i)
        if (iequals(windows[i].character, name)) return i;
    for (std::size_t i = 0; i < windows.size(); ++i)
        if (iequals(windows[i].entry.username, name)) return i;
    return std::nullopt;
}

std::vector<std::size_t> box_set_rows(const std::vector<BoxViewRow>& windows, const BoxSet* named) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const bool in = named ? std::ranges::any_of(named->entries, [&](const BoxEntry& e) {
                                    return iequals(e.username, windows[i].entry.username);
                                })
                              : !windows[i].other_set;
        if (in) out.push_back(i);
    }
    return out;
}

} // namespace hailstone::app
