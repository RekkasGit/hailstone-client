#pragma once

// /hssetting <name> [value] (docs/commands.md "Settings by command"): one command for the settings worth changing from
// chat, a social or a script. A setting is a client option (ClientApp::option_value) under the name UI packs give it,
// with its values in the words and numbers Options shows. Only what is in the list can be set: a script's line reaches
// this too, so an option the player alone may change (Streamer Mode, reading tells aloud, the cursor's hotkey) stays out.
// A new setting is a row of kHsSettings.

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hailstone::app {

// What /hssetting asks of the client: an option's value (none: this client has not got it), setting one, and the
// choices of one that lists them.
struct HsSettingHost {
    std::function<std::optional<int>(std::string_view option)> get;
    std::function<void(std::string_view option, int value)> set;
    std::function<std::vector<std::string>(std::string_view option)> choices;
};

// Runs what follows /hssetting and gives the lines to show. Nothing: the settings there are. A name: its value now and
// what it takes. A name and a value: sets it. Names go in any case, with or without their underscores, and with
// hailstone.ini's "display." before them; a value of several words with or without quotes.
std::vector<std::string> run_hssetting(std::string_view args, const HsSettingHost& host);

// The text of a value: what is between quotes, else all of it, without the spaces around it. Empty for none, or for
// more after the closing quote.
std::string hssetting_value(std::string_view text);

} // namespace hailstone::app
