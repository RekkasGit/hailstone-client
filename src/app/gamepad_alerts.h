#pragma once

#include <string_view>

#include "game/gamepad_alerts.h"

namespace hailstone::net {
struct ChatEvent;
class GameConnection;
}

namespace hailstone::app {

// Called for live chat after the client's filters, before the UI takes ownership of the line.
bool is_pad_tell(const net::ChatEvent& event, std::string_view player);

// A null settings pointer skips sampling while alerts are disabled. Consume one-shot events in either
// case so nothing replays on return. Readiness also controls manual pulses during zone changes.
game::PadAlertSnapshot read_pad_alerts(net::GameConnection& conn, bool ready, bool tell,
                                      const game::PadAlertSettings* settings);

} // namespace hailstone::app
