#pragma once

// /hsbox (Hailstone's own): a box set's windows from the chat line, as the Box Set window's buttons
// (docs/research/headless-boxes.md "Attaching"). ClientApp runs it (client_app_box.cpp); the words and the name are
// read here, so they are tested without a window.
//   /hsbox attach <name>   show that box here (a display login)       /hsbox detach      stop showing it
//   /hsbox camp <name>     camp that box to character select          /hsbox close <name> end that window or box
//   /hsbox close-all       end every other window of the set           /hsbox camp-all    camp its boxes in the world
//   /hsbox close-all <set>, camp-all <set>   the same for the set named, whichever set its characters started from

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/box_view.h"

namespace hailstone::app {

inline constexpr std::string_view kHsboxUsage =
    "Usage: /hsbox attach <character> | detach | camp <character> | camp-all [set] | close <character> | close-all "
    "[set]";

struct HsboxCommand {
    enum class Kind { Usage, Attach, Detach, Camp, CampAll, Close, CloseAll };
    Kind kind = Kind::Usage;
    std::string name; // Attach, Camp, Close: the character (or account) named; CampAll, CloseAll: the set ("" none)
};

// The words after /hsbox, ignoring case; Usage when they are not one of the forms above.
HsboxCommand parse_hsbox(std::string_view args);

// The set's window `name` names (a row of app/box_view.h's view): its character (as it plays, else its set's
// entry's) or else its account, ignoring case. A character wins over an account of the same name.
std::optional<std::size_t> find_box_window(const std::vector<BoxViewRow>& windows, std::string_view name);

// The rows camp-all and close-all mean: those whose account is in `named`, whichever set they were started from; with
// none named, the viewed set's (not BoxViewRow::other_set).
std::vector<std::size_t> box_set_rows(const std::vector<BoxViewRow>& windows, const BoxSet* named);

} // namespace hailstone::app
