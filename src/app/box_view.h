#pragma once

// A box set's windows as every window sees them (docs/research/headless-boxes.md "Running boxes"). Two parts, kept
// apart:
//   - the launch (app/box_launcher.h): what this window started itself, its start queue and its crash restarts, which
//     need the processes' handles;
//   - the running windows: the set's other accounts whose window or box runs, found by their status files and locks
//     (core/box_status.h), whichever window started them. Listing them, attaching to a box, camping, entering the
//     world and closing need nothing more: the status says the state, the lock that it runs, the command file and
//     the stream link take the commands.
// The launch panel, the Box Set window's Logged in characters, /hsbox and the display's boxes read these rows.

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/box_launcher.h"
#include "core/box_sets.h"
#include "core/box_status.h"

namespace hailstone::app {

struct BoxViewRow {
    BoxEntry entry;                    // the set's (a launch window's: as it was started)
    std::optional<std::size_t> launch; // its window in this window's launch; none: a running window found by its status
    BoxWindowState state = BoxWindowState::Waiting;
    std::string character; // as it plays (its status's), else its entry's
    std::string note;
    bool self = false;    // this window
    bool running = false; // its window or box runs (this window's: always)
    bool box = false;     // a running headless box (one the display can show)
    bool skipped = false; // a launch window left out (Skip, Stop)
    int launches = 0;     // started by this window, how many times
};

// The launch's windows first, in its order, then `set`'s other accounts whose status `status_of` finds (a running
// window or box: its lock held), in the set's order; never `own_account` (this window's, "" none) a second time.
// `status_of` answers the last read of an account's running status (nullopt: none runs, or not read yet).
std::vector<BoxViewRow> box_view_rows(const BoxLauncher& launcher, const BoxSet* set, std::string_view own_account,
                                      const std::function<std::optional<BoxStatus>(std::string_view)>& status_of);

// The set an in-game window without a launch of its own views: the one picked in its Box Set window (`picked`, "" none),
// else the first holding the window's account, else the login screen's (`login_set`, null none). A window showing a box
// (`shown_account`, "" none) plays no character, so the set has to hold the box: the picked one or the login screen's
// when it does, else the first that does. With a set that does not, the box would seem gone and be let go of.
const BoxSet* box_view_pick(const BoxSets& all, std::string_view picked, std::string_view own_account,
                            const BoxSet* login_set, std::string_view shown_account);
// `set` (a launch's) with the shown box's account among its entries: taken from box_view_pick's set when it has none.
void box_view_keep_shown(BoxSet& set, const BoxSets& all, const BoxSet* login_set, std::string_view shown_account);

// The accounts whose status the view needs read: the launch's started windows and the set's other accounts.
std::vector<std::string> box_view_accounts(const BoxLauncher& launcher, const BoxSet* set, std::string_view own_account);

} // namespace hailstone::app
