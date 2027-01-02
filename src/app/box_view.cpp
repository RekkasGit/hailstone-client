#include "app/box_view.h"

#include <algorithm>

#include "core/ascii_case.h"

namespace hailstone::app {

namespace {

bool listed(const std::vector<std::string>& names, std::string_view name) {
    return std::ranges::any_of(names, [&](const std::string& n) { return iequals(n, name); });
}

const BoxEntry* entry_of(const BoxSet& set, std::string_view account) {
    const auto it = std::ranges::find_if(set.entries, [&](const BoxEntry& e) { return iequals(e.username, account); });
    return it == set.entries.end() ? nullptr : &*it;
}

const BoxSet* first_holding(const BoxSets& all, std::string_view account) {
    if (account.empty()) return nullptr;
    const auto it = std::ranges::find_if(all.sets, [&](const BoxSet& s) { return entry_of(s, account) != nullptr; });
    return it == all.sets.end() ? nullptr : &*it;
}

} // namespace

std::vector<BoxViewRow> box_view_rows(const BoxLauncher& launcher, const BoxSet* set, std::string_view own_account,
                                      const std::function<std::optional<BoxStatus>(std::string_view)>& status_of) {
    std::vector<BoxViewRow> rows;
    std::vector<std::string> seen;
    const auto& ws = launcher.windows();
    for (std::size_t i = 0; i < ws.size(); ++i) {
        const auto& w = ws[i];
        BoxViewRow r;
        r.entry = w.entry;
        r.launch = i;
        r.state = w.state;
        r.character = !w.character.empty() ? w.character : w.entry.character;
        r.note = w.note;
        r.self = w.self;
        r.running = w.self || w.running();
        r.box = w.entry.headless && w.running();
        r.skipped = w.skipped;
        r.launches = w.launches;
        seen.push_back(w.entry.username);
        rows.push_back(std::move(r));
    }
    if (!set) return rows;
    for (const BoxEntry& e : set->entries) {
        if (listed(seen, e.username) || (!own_account.empty() && iequals(e.username, own_account))) continue;
        const auto st = status_of(e.username);
        if (!st) continue; // (not running: a window this one did not start is listed only while it runs)
        BoxViewRow r;
        r.entry = e;
        r.state = st->state;
        r.character = !st->character.empty() ? st->character : e.character;
        r.note = st->note;
        r.running = true;
        r.box = !st->epoch.empty(); // (a headless box: it has a stream link)
        r.entry.headless = r.box;
        seen.push_back(e.username);
        rows.push_back(std::move(r));
    }
    return rows;
}

const BoxSet* box_view_pick(const BoxSets& all, std::string_view picked, std::string_view own_account,
                            const BoxSet* login_set, std::string_view shown_account) {
    const BoxSet* const pick = picked.empty() ? nullptr : find_box_set(all, picked);
    if (!shown_account.empty()) {
        if (pick && entry_of(*pick, shown_account)) return pick;
        if (login_set && entry_of(*login_set, shown_account)) return login_set;
        if (const BoxSet* set = first_holding(all, shown_account)) return set;
    }
    if (pick) return pick;
    if (const BoxSet* set = first_holding(all, own_account)) return set;
    return login_set;
}

void box_view_keep_shown(BoxSet& set, const BoxSets& all, const BoxSet* login_set, std::string_view shown_account) {
    if (shown_account.empty() || entry_of(set, shown_account)) return;
    const BoxSet* from = box_view_pick(all, {}, {}, login_set, shown_account);
    if (const BoxEntry* e = from ? entry_of(*from, shown_account) : nullptr) set.entries.push_back(*e);
}

std::vector<std::string> box_view_accounts(const BoxLauncher& launcher, const BoxSet* set, std::string_view own_account) {
    std::vector<std::string> out;
    for (const auto& w : launcher.windows())
        if (!w.self && !listed(out, w.entry.username)) out.push_back(w.entry.username);
    if (set)
        for (const auto& e : set->entries)
            if (!listed(out, e.username) && !(own_account.size() && iequals(e.username, own_account)))
                out.push_back(e.username);
    return out;
}

} // namespace hailstone::app
