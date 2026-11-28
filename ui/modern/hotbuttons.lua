-- The Modern action bars use the stock slot, page and drag/drop actions, with geometry shared by the manager.
local API = hs.UI
local hud = dofile("lib/hud.lua")
local layout = dofile("lib/hotbar_layout.lua")
local tiles = dofile("lib/hotbar_tiles.lua")
local state = dofile("lib/hotbar_manager_state.lua")
local binds = dofile("lib/hotbar_manager_bindings.lua")
local actions = dofile("lib/hotbar_manager_actions.lua")
local snap = dofile("lib/snap.lua")
local T, C = hud.T, hud.T.color
local SLOT_COUNT = 12
local EDIT_LABEL_HEIGHT = 27

local function bar(index)
  local window = layout.window(index)
  local name = index == 1 and "Hotbuttons" or "Hotbuttons " .. index
  local label = "Hotbar " .. index
  local perRowKey = "hud.perRow." .. window
  local lockKey = "hud.lockLayout." .. window
  local function layoutLocked() return ui.GetSetting(lockKey) == "1" end

  local slotTiles = tiles.new()
  for i = 1, SLOT_COUNT do
    local id = tiles.ids[i]
    slotTiles[i].onRight = function(phase, outside)
      if state.mode then return end
      if phase == "rightheld" then API.hotbars.Click(window, id, "rightheld")
      elseif phase == "rightup" and not outside then API.hotbars.Click(window, id, "right") end
    end
  end

  local config, settings, geometry, context, placing, binding, shown, identified, barLabel, padding
  local bindSlot, bindPage, bindBank
  local opts = { resizable = { 40, 40 } }
  local appearance = {}
  local handleName = "###hotbar_placement_" .. index

  local function setShape(columns)
    if config.legacyColumns and not state.mode then
      ui.SetSetting(perRowKey, columns)
    else
      state.update(index, "rows", math.ceil(config.count / columns))
    end
  end

  opts.size = function(s)
    local io = ui.GetIO()
    local count = binding and SLOT_COUNT or config.count
    geometry = layout.geometry(config, count, s, io.width, io.height - padding * s)
    local width = geometry.width
    if barLabel then width = math.max(width, 117) end
    return width, geometry.height + padding
  end

  opts.onResize = function(w, h)
    local g = geometry
    local byWidth = math.abs(w - g.width) >= math.abs(h - g.height)
    local columns
    if byWidth then
      local pager = g.vertical and 0 or g.pager
      columns = math.floor((w - pager - 14 + g.gap) / (g.size + g.gap) + 0.5)
    else
      local pager = g.vertical and g.pager or 0
      local rows = math.max(1, math.floor((h - pager - 14 + g.gap) / (g.size + g.gap) + 0.5))
      columns = math.ceil(config.count / rows)
    end
    columns = math.max(1, math.min(config.count, columns))
    if columns ~= g.cols then setShape(columns) end
  end

  opts.locked = function() return layoutLocked() or (not placing and settings.positionsLocked) end
  opts.showOverride = function(stockShown, layoutMode)
    if state.mode == "bind" then return binding end
    if placing then return config.enabled or state.selected == index end
    if not state.mode and not stockShown then return false end
    return (layoutMode and config.enabled) or shown
  end
  opts.position = function(x, y, W, H, w, h, s)
    if config.anchor == 0 then
      if state.hasOverride(index, "x") then x = config.x end
      if state.hasOverride(index, "y") then y = config.y end
    else
      local uiScale = ui.GetIO().uiScale or 1
      x, y = layout.origin(config.anchor, W, H, geometry.width * s, geometry.height * s, uiScale)
      x, y = x + config.x * uiScale, y + config.y * uiScale
    end
    return x, y - padding * s
  end

  opts.useDefaultPosition = function()
    return config.automaticPosition and state.hasOverride(index, "automaticPosition")
  end

  opts.onMove = function(x, y, W, H, w, h)
    if not state.mode and config.anchor == 0 and not state.hasOverride(index, "x") and not state.hasOverride(index, "y") then
      return false
    end
    local s = hud.WindowScale(window)
    local uiScale = ui.GetIO().uiScale or 1
    local anchor = config.anchor == 0 and 1 or config.anchor
    x = math.max(0, math.min(x, W - w))
    y = math.max(0, math.min(y, H - h)) + padding * s
    local ox, oy = layout.origin(anchor, W, H, geometry.width * s, geometry.height * s, uiScale)
    local round = function(v) return math.floor(v + 0.5) end
    state.setPosition(index, anchor, round((x - ox) / uiScale), round((y - oy) / uiScale))
    return true
  end

  opts.moveGrid = function()
    local io = ui.GetIO()
    if io.shift then return end
    if placing or state.mode then return settings.snap and settings.snapSize * (io.uiScale or 1) or nil end
    return snap.Grid()
  end

  opts.onResetPosition = function()
    if config.anchor ~= 0 or state.hasOverride(index, "x") or state.hasOverride(index, "y") then
      state.resetPosition(index)
    end
  end

  opts.menu = function()
    if ui.MenuItem("Hotbar Manager") then state.open(index) end
    ui.BeginDisabled(opts.locked())
    ui.SetNextItemWidth(180)
    if config.legacyColumns then
      local columns, changed = ui.SliderInt("Buttons per row", geometry.cols, 1, config.count)
      if changed then setShape(columns) end
    else
      local rows, changed = ui.SliderInt("Rows", config.rows, 1, config.count)
      if changed then state.update(index, "rows", rows) end
    end
    ui.EndDisabled()
  end

  local function stepPage(delta)
    API.windows.ClickChild(window, delta < 0 and "HB_PageUpButton" or "HB_PageDownButton", "left")
  end

  local function hitSlot(i, bx, by, sz, navigating)
    if not navigating then return T.Hit(tiles.hits[i], bx, by, bx + sz, by + sz, false) end
    local wx, wy = ui.GetWindowPos()
    ui.SetCursorPos(bx - wx, by - wy)
    return ui.InvisibleButton(tiles.hits[i], sz, sz, ui.ButtonFlags.EnableNav)
  end

  local function identify(x, y, w, s)
    local active = state.selected == index or identified
    local canMove = placing and not hud.Locked(window) and not layoutLocked()
    local bx, by = x + 1, y + 1
    local text = label .. (canMove and " · Move" or placing and " · Locked" or "")
    local tw = T.TextSize(text, T.font.small)
    local bw, bh = math.min(w, tw + 14 * s), 22 * s
    if placing then
      -- Only the labeled handles own pointer input. Overlapping bar footprints remain transparent to these
      -- handles, so a handle can be reached even when it falls on top of another bar's tiles.
      ui.SetNextWindowPos(bx, by, ui.Cond.Always)
      ui.SetNextWindowSize(bw, bh, ui.Cond.Always)
      ui.PushStyleVar(ui.StyleVar.WindowPadding, 0, 0)
      ui.PushStyleVar(ui.StyleVar.WindowMinSize, 1, 1)
      ui.PushStyleVar(ui.StyleVar.WindowBorderSize, 0)
      local flags = ui.WindowFlags.NoDecoration | ui.WindowFlags.NoBackground | ui.WindowFlags.NoMove |
           ui.WindowFlags.NoSavedSettings | ui.WindowFlags.NoFocusOnAppearing | ui.WindowFlags.NoScrollWithMouse
      local visible = ui.Begin(handleName, nil, flags)
      ui.PopStyleVar(3)
      if not visible then ui.End(); return end
      ui.SetCursorPos(0, 0)
      local clicked = ui.InvisibleButton("##place_hotbar", bw, bh, ui.ButtonFlags.EnableNav)
      local focused = ui.IsItemFocused()
      if clicked or ui.IsItemActive() or focused then state.selected = index end
      if canMove then
        local moving = ui.IsItemActive() and ui.IsMouseDragging(ui.Mouse.Left)
        if moving then
          hud.DragItem()
          local grid = opts.moveGrid()
          if grid then snap.DrawGrid(grid, C.accent) end
        end
        if focused then
          ui.CaptureKeyboard()
          local step = opts.moveGrid() or (ui.GetIO().uiScale or 1)
          local dx, dy = 0, 0
          if ui.IsKeyPressed(ui.Key.LeftArrow) then dx = -step end
          if ui.IsKeyPressed(ui.Key.RightArrow) then dx = step end
          if ui.IsKeyPressed(ui.Key.UpArrow) then dy = -step end
          if ui.IsKeyPressed(ui.Key.DownArrow) then dy = step end
          if dx ~= 0 or dy ~= 0 then hud.NudgeItem(dx, dy) end
        end
      elseif ui.IsItemHovered() then
        ui.SetTooltip("Unlock this frame’s layout to move it.")
      end
    end
    local fill = active and C.titleActive or C.title
    ui.DrawRectFilled(bx, by, bx + bw, by + bh, fill[1], fill[2], fill[3], 0.98, 4 * s)
    ui.DrawRect(bx, by, bx + bw, by + bh, C.accent[1], C.accent[2], C.accent[3], active and 0.9 or 0.45, 4 * s, 1)
    T.Text(bx + 7 * s, by + 3 * s, text, C.text, T.font.small)
    if placing then ui.End() end
  end

  local function body(x, y, w, h, s)
    if barLabel then
      ui.PushStyleVar(ui.StyleVar.Alpha, 1)
      identify(x, y, w, s)
      ui.PopStyleVar()
    end
    y, h = y + padding * s, h - padding * s
    local g = geometry
    layout.recordPosition(index, x, y)
    if config.frame or placing or binding then T.Panel(x, y, x + w, y + h, s, { radius = 6 }) end
    if placing or binding or identified then
      local color = C.accent
      local selected = index == state.selected or binding or identified
      ui.PushStyleVar(ui.StyleVar.Alpha, 1)
      ui.DrawRect(x + 1, y + 1, x + w - 1, y + h - 1, color[1], color[2], color[3],
           selected and 0.96 or 0.55, 6 * s, selected and 2 * s or s)
      ui.PopStyleVar()
    end

    local paging = API.hotbars.Paging and API.hotbars.Paging(index)
    local page = bindPage or paging and paging.effectivePage
    if not page then
      local pageLabel = API.windows.Text(window, "HB_HorizontalCurrentPageLabel")
      page = tonumber(pageLabel) or 1
    end
    local normalInput = not placing and not binding and not config.clickThrough and not hud.Unlocked()
    local previewActions = state.mode == "manager"
    tiles.pager(g, page, x, y, w, h, s, normalInput and stepPage or nil)
    local holding = normalInput and API.cursor.HoldingButton()
    local dragLocked = settings.buttonsLocked or layoutLocked()
    local tooltips = config.tooltip and settings.tooltipPolicy ~= "Never" and
         (settings.tooltipPolicy ~= "Out of combat" or not context.combat)
    local sz = g.size * s

    for i = 1, g.count do
      local t = slotTiles[i]
      local id = tiles.ids[i]
      local dx, dy = layout.cell(g, i, config.flipSlots, config.flipRows)
      local bx, by = x + dx * s, y + dy * s
      local info, sourceBar
      if state.mode and API.hotbars.PageInfo then
        local sourcePage, sourceSlot
        sourceBar, sourcePage, sourceSlot = actions.source(index, page, i)
        if sourceBar or binding then
          info = API.hotbars.PageInfo(sourceBar or index, sourcePage or page, sourceSlot or i, t.info)
        end
      end
      if not info then info = API.hotbars.Info(window, id, t.info) end
      local key
      if binding or config.keys then
        if binds.key then
          key = binds.key(index, i, bindBank or 1)
          if not binding and key == "" then key = binds.key(index, i, 2) end
        end
        if key == nil then key = API.windows.Text(window, id) end
      end
      tiles.tile(t, info, config, bx, by, sz, s, key, settings.rangeCue, placing or binding)

      if binding then
        local clicked = hitSlot(i, bx, by, sz, true)
        if (clicked or ui.IsItemHovered() or ui.IsItemFocused()) and binds.hover then
          binds.hover(index, i, ui.IsItemHovered(), clicked)
        end
        if bindSlot == i then
          ui.DrawRect(bx, by, bx + sz, by + sz, C.accent[1], C.accent[2], C.accent[3], 1, 5 * s, 2 * s)
        end
      elseif normalInput then
        local clicked = hitSlot(i, bx, by, sz, false)
        local item, hovered = ui.GetItemID(), ui.IsItemHovered()
        if info.kind ~= "empty" or config.grid then T.HoverFx(bx, by, bx + sz, by + sz, s, 6) end
        if tooltips and hovered then
          if info.social and info.tooltip ~= "" then ui.SetTooltip(info.tooltip)
          elseif info.label ~= "" then ui.SetTooltip(info.label) end
        end
        if previewActions and not dragLocked and not holding and info.kind ~= "empty" and
              ui.IsItemActive() and ui.IsMouseDragging(ui.Mouse.Left) then actions.drag(index, page, i) end
        local moving = previewActions and not holding and not dragLocked and actions.dragging()
        local overDrop = not dragLocked and (holding or moving) and
            ui.IsMouseHoveringRect(bx, by, bx + sz, by + sz) and
            ui.IsWindowHovered(ui.HoveredFlags.ChildWindows | ui.HoveredFlags.AllowWhenBlockedByActiveItem)
        local drop = overDrop and ui.IsMouseReleased(ui.Mouse.Left)
        if previewActions then
          if holding and not dragLocked and (overDrop or hovered) then
            if sourceBar then
              ui.SetTooltip("Apply or revert the pending button move first.")
            elseif drop or clicked then
              API.hotbars.Click(window, id, "left")
            end
          elseif moving then
            local from = actions.originIs(index, page, i)
            if drop then
              actions.drop(index, page, i)
            elseif overDrop or from then
              ui.DrawRect(bx, by, bx + sz, by + sz, C.accent[1], C.accent[2], C.accent[3], 1, 5 * s, 2 * s)
              if overDrop and not from then
                ui.SetTooltip("Move to " .. label .. " · Page " .. page .. " · Button " .. i)
              end
            end
          end
        else
          local pickedUp = not dragLocked and T.DragFrom(window, id)
          if drop or (clicked and not pickedUp and (not holding or not dragLocked) and
                (info.kind ~= "empty" or config.grid or holding)) then API.hotbars.Click(window, id, "left") end
          if ui.IsItemClicked(ui.Mouse.Right) and not ui.GetIO().alt then
            T.RightPressStart(item, t.onRight)
            T.TakeRightClick()
          end
          T.RightPressFrame(item, t.onRight, hovered)
        end
      end
    end
  end

  ui.window(name, function()
    if not API.session.InGame() then return end
    if not state.mode and not API.windows.Shown(window) then return end
    actions.tick()
    config, settings, context = state.bar(index), state.settings(), layout.context()
    placing = state.mode == "place"
    local bindBar
    if state.mode == "bind" and binds.target then bindBar, bindSlot, bindPage, bindBank = binds.target()
    else bindSlot, bindPage, bindBank = nil, nil, nil end
    binding = bindBar == index
    shown = layout.shown(config, context)
    identified = shown and state.mode == "manager" and state.identify == index
    barLabel = placing or identified
    padding = barLabel and EDIT_LABEL_HEIGHT or 0
    opts.panel = false
    opts.inputs = not placing and (binding or not config.clickThrough)
    opts.editorHandle = state.mode ~= nil
    opts.behindEditor = state.mode == "manager" or binding
    appearance.editing = placing or binding
    appearance.opacity = state.hasOverride(index, "opacity") and config.opacity / 100 or nil
    appearance.fadeOpacity = state.hasOverride(index, "fadeOpacity") and config.fadeOpacity / 100 or nil
    appearance.fadeDelay = state.hasOverride(index, "fadeDelay") and config.fadeDelay / 1000 or nil
    if state.hasOverride(index, "fade") then appearance.fade = config.fade else appearance.fade = nil end
    opts.appearance = appearance
    hud.Window(window, name, opts, body)
  end)
end

for index = 1, 10 do bar(index) end
