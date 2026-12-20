#pragma once

// A left click in the world on a spawn (CEverQuest::LMouseUp's ClickedPlayer, then LeftClickedOnPlayer): the window's
// own, and a headless box's for the display that picked the spawn from its view (docs/research/headless-boxes.md,
// "Commands": the display sends the box a WorldClick).

#include <cstdint>

namespace hailstone::net { class GameConnection; }

namespace hailstone::app {

class UiApi;

// The click on spawn `id`: targeted, its lines, the context tip, or the cursor's item or coin given to it
// (DropItemOrMoneyOnPlayer). `previous_target` (CTargetManager +0x168) takes the target it replaced, when given.
void left_click_spawn(net::GameConnection& conn, UiApi* ui, std::uint32_t id, std::uint32_t* previous_target);

} // namespace hailstone::app
