-- The window dock: a HUD frame with a button for each dialog sent to it (lib/hud.lua: the roll-up button beside a
-- dialog's close box, a double click on its title bar, or its menu's "Send to dock"). A click on a button brings that
-- dialog back where it was, in front. Off until it is switched on in Options > Windows (hud.dock). Shown while something is docked, and in layout mode so it can be placed; moved,
-- scaled, sized and locked as the other frames are.
-- The buttons fill a grid: as many columns of equal width as the dock's width holds (one row until the player sizes
-- it), and as many rows as they need; a dock sized too low for them grows to fit.
local hud = dofile("lib/hud.lua")
local T = hud.T
local C = T.color
local KEY = "WindowDock"
local FONT = T.font.small
-- design pixels: the padding, the gap between buttons, a button's height and side padding, the narrowest and widest
-- button, and the empty strip's width (layout mode)
local PAD, GAP, BUTTON_H, SIDE, CELL_MIN, CELL_MAX, EMPTY_W = 4, 4, 20, 10, 80, 180, 120

-- The button width the labels ask for (design pixels), worked out when the list or the display's scale changes.
local measured = { rev = -1, uiScale = -1, cell = CELL_MIN, cols = 1, colsRev = -1 }
local function cellWidth(list)
  local uiScale = ui.GetIO().uiScale or 1
  if measured.rev == list.rev and measured.uiScale == uiScale then return measured.cell end
  local widest = 0
  for _, e in ipairs(list) do
    -- (measured outside the frame, at the display's scale alone: design pixels once divided by it)
    widest = math.max(widest, T.TextSize(e.title, FONT) / uiScale)
    e.hit = "##dock." .. e.id
    e.fitW = nil
  end
  measured.rev, measured.uiScale = list.rev, uiScale
  measured.cell = math.max(CELL_MIN, math.min(CELL_MAX, widest + 2 * SIDE))
  return measured.cell
end

-- Columns and rows for n buttons in a dock `width` design pixels wide.
local function grid(n, width, cell)
  local cols = math.max(1, math.min(n, (width - 2 * PAD + GAP) // (cell + GAP)))
  return cols, (n + cols - 1) // cols
end
local function heightFor(rows) return 2 * PAD + rows * BUTTON_H + (rows - 1) * GAP end

local OPTS = {
  hudKey = KEY,
  shown = function() return #hud.DockEntries() > 0 end,
  showOverride = function(shown, layout) return shown or layout end,
  excludeFromLayout = true,
  resizable = { CELL_MIN + 2 * PAD, heightFor(1) },
  -- the size before the player picks one: one row
  size = function()
    local list = hud.DockEntries()
    if #list == 0 then return EMPTY_W, heightFor(1) end
    local cell = cellWidth(list)
    return 2 * PAD + #list * cell + (#list - 1) * GAP, heightFor(1)
  end,
  -- at least one button wide, and tall enough for every row
  grow = function(dw, dh)
    local list = hud.DockEntries()
    if #list == 0 then return dw, dh end
    local cell = cellWidth(list)
    dw = math.max(dw, cell + 2 * PAD)
    local cols, rows = grid(#list, dw, cell)
    -- (the grid is worked out here, from the design width, once: the frame's screen width is rounded, and dividing
    -- it by the scale again can fall just under a column's edge)
    measured.cols, measured.colsRev = cols, list.rev
    return dw, math.max(dh, heightFor(rows))
  end,
  -- left of the menu button in the bottom right corner
  place = function(W, H, w, h, s) return W - w - 70 * s, H - h - 12 * s end,
}

local function draw(x, y, w, h, s)
  local list = hud.DockEntries()
  local _, th = T.TextSize("Ag", FONT)
  if #list == 0 then
    T.Text(x + w / 2, y + (h - th) / 2, "Window dock", C.muted, FONT, "center")
    return
  end
  -- (an entry that came in after this frame's size and grow: drawn from the next frame)
  if measured.rev ~= list.rev or measured.colsRev ~= list.rev then return end
  local cols = measured.cols
  local cw = (w / s - 2 * PAD - (cols - 1) * GAP) / cols -- (the columns share the width)
  local A = C.accent
  local i = 0
  for _, e in ipairs(list) do
    if hud.DockLive(e.id) then
      local col, row = i % cols, i // cols
      i = i + 1
      local bx = x + (PAD + col * (cw + GAP)) * s
      local y0 = y + (PAD + row * (BUTTON_H + GAP)) * s
      local bw, y1 = cw * s, y0 + BUTTON_H * s
      if e.fitW ~= bw then e.label, e.fitW = T.Fit(e.title, bw - 2 * SIDE * s, FONT), bw end
      local clicked = T.Hit(e.hit, bx, y0, bx + bw, y1)
      local dragged = hud.DragItem()
      local over, active = ui.IsItemHovered(), ui.IsItemActive()
      local fill = active and 0.40 or over and 0.30 or 0.14
      ui.DrawRectFilled(bx, y0, bx + bw, y1, A[1], A[2], A[3], fill, 4 * s)
      ui.DrawRect(bx, y0, bx + bw, y1, A[1], A[2], A[3], over and 0.9 or 0.35, 4 * s, 1)
      T.Text(bx + bw / 2, y0 + (y1 - y0 - th) / 2, e.label, C.text, FONT, "center")
      if over and not dragged then ui.SetTooltip("Bring back " .. e.title) end
      if clicked and not dragged then hud.DockRestore(e.id) end
    end
  end
  -- An entry's dialog can stop being drawn with nothing the dock reads changing (its script stopped, or closed it
  -- without asking hud.Dialog): look again in a second.
  ui.RedrawIn(1)
end

ui.window("Window Dock", function()
  -- Options > Windows > Window Dock (hud.dock "1", the pack's setting; off by default): off, dialogs roll up to
  -- their title bars
  local on = ui.GetSetting("hud.dock") == "1"
  hud.DockSwitch(on)
  if not on or not hs.UI.session.InGame() then return end
  hud.Window(nil, "Window Dock", OPTS, draw)
end)
