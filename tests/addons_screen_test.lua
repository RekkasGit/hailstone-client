-- The modern add-on card (ui/modern/lib/addons_screen.lua) run over a stand-in `ui`, `hs` and pregame lib: no drawing.
-- What is checked: the list's groups and tabs, the search and kind filter, Update all (ready rows only, one name a
-- frame, waiting for the row it sent), Needs a look (blocked, failed and removal rows), Try again, that Install comes
-- only from a press on an offer, the Remove and switch questions, the switch keys, the card's size on a narrow or short
-- screen, that pushes, begins and text wraps balance on every path, and that missing contract fields do not break the
-- card. Each check counts; a failed one stops the script.
CLIENT_ROOT = CLIENT_ROOT or (arg and arg[1]) or "."
local base = CLIENT_ROOT .. "/ui/modern/"
local real_dofile = dofile

local checks = 0
local function check(value, why) checks = checks + 1; assert(value, why) end

-- ---------------------------------------------------------------- stand-ins
local function enum() return setmetatable({}, { __index = function() return 0 end }) end
local noop = function() end
local pressed, pushes, selectKey, switchResult, calls = nil, {}, nil, nil, {}
local frameCall = nil        -- the last LoginDo of a frame: the client keeps only that one (client_app_ui.cpp)
local drawn = {}             -- the texts the card draws (T.Text, ui.TextWrapped)
local circles = 0            -- the bullet dots the card draws (ui.DrawCircleFilled)
local setY = {}              -- the y of each ui.SetCursorPos
local cursorY = 0            -- the cursor's y (0 unless a test sets it)
local events = {}            -- the buttons and tab bars of the last frame, in drawing order
local childH = {}            -- the height each child was begun with
local depth = {}             -- open pushes, begins and wraps per kind; all 0 after a card
local winW, winH, ioH = 960, 700, 700
local frameNo = 0            -- the frame counter: card() adds one a frame; a test that skips frames adds to it directly
local confirmAnswer, lastConfirm = nil, nil
local function curId() return pushes[#pushes] end
local function bump(key, d) depth[key] = (depth[key] or 0) + d end

ui = setmetatable({
  InputTextFlags = enum(), TableFlags = enum(), TableColumnFlags = enum(), TabItemFlags = enum(),
  PushID = function(id) pushes[#pushes + 1] = id; bump("id", 1) end,
  PopID = function() pushes[#pushes] = nil; bump("id", -1) end,
  PushFont = function() bump("font", 1) end,
  PopFont = function() bump("font", -1) end,
  PushTextWrapPos = function() bump("wrap", 1) end,
  PopTextWrapPos = function() bump("wrap", -1) end,
  BeginDisabled = function() bump("disabled", 1) end,
  EndDisabled = function() bump("disabled", -1) end,
  BeginChild = function(id, _, h) bump("child", 1); childH[id] = h; return true end,
  EndChild = function() bump("child", -1) end,
  GetIO = function() return { width = winW, height = ioH } end,
  GetWindowSize = function() return winW, winH end,
  GetWindowPos = function() return 0, 0 end,
  GetFrameCount = function() return frameNo end,
  Button = function(label) events[#events + 1] = "button:" .. label; return pressed ~= nil and label == pressed end,
  Selectable = function() return selectKey ~= nil and curId() == selectKey end,
  Checkbox = function(id, v)
    if id == "##on" and switchResult then return switchResult.value, switchResult.changed end
    return v, false
  end,
  InputTextWithHint = function(_, _, value) return value end,
  CalcTextSize = function() return 10, 14 end,
  TextColored = function(_, _, _, _, text) drawn[#drawn + 1] = text end,
  TextWrapped = function(text) drawn[#drawn + 1] = text end,
  DrawCircleFilled = function() circles = circles + 1 end,
  GetCursorPos = function() return 0, cursorY end,
  SetCursorPos = function(_, y) setY[#setY + 1] = y end,
  GetCursorScreenPos = function() return 0, 0 end,
  GetContentRegionAvail = function() return 400 end,
  BeginTabBar = function() events[#events + 1] = "tabs"; return false end,
  BeginTabItem = function() return false end,
  BeginCombo = function() return false end,
  BeginTable = function() return false end,
  OpenPopup = noop,
}, { __index = function() return noop end })

hs = { UI = { pregame = {
  LoginDo = function(...) frameCall = { ... } return true end,
  LoginSet = function(...) calls[#calls + 1] = { ... } return true end,
} } }

-- The pregame lib: its helpers reduced to what the card calls (Primary and Row go through the stand-in ui).
local palette = {}
for _, key in ipairs({ "text", "muted", "faint", "accent", "onAccent", "gold", "good", "danger", "frame", "frameBorder" }) do
  palette[key] = { 1, 1, 1, 1 }
end
local P = {
  T = {
    color = palette,
    font = { tiny = 2, small = 3, normal = 5, large = 6, huge = 6 },
    Text = function(_, _, text) drawn[#drawn + 1] = text end,
    TextSize = function() return 10, 14 end,
    Fit = function(text) return text end,
    Setting = function() return nil end,
  },
  Muted = function(text) drawn[#drawn + 1] = text end, Faint = noop, Heading = noop, Tip = noop, Status = noop, Spinner = noop, AlignRight = noop,
  ButtonsWidth = function(labels) return 100 * #labels end,
  Primary = function(label, _, _, enabled) return enabled and ui.Button(label) end,
  Danger = function(label, _, _, enabled) return enabled and ui.Button(label) end,
  Row = function() return ui.Selectable(), false, 0, 0, 200, 30 end,
  Confirm = function(id, question, note, action)
    lastConfirm = { id = id, question = question, note = note, action = action }
    return confirmAnswer ~= nil and id == confirmAnswer
  end,
}

dofile = function(p)
  if p == "lib/pregame.lua" then return P end
  return real_dofile(base .. p)
end
local addons = dofile("lib/addons_screen.lua")
local I = addons.internals
local st = I.state

-- ---------------------------------------------------------------- fixtures
local function reset()
  calls, frameCall, drawn, childH, depth, pushes = {}, nil, {}, {}, {}, {}
  circles, setY, cursorY = 0, {}, 0
  pressed, selectKey, switchResult, confirmAnswer, lastConfirm = nil, nil, nil, nil, nil
  winW, winH, ioH = 960, 700, 700
  st.tab, st.query, st.kind, st.sel, st.model, st.summary = "installed", "", "", {}, nil, nil
  st.pending, st.ask, st.askOpen, st.removeAsk, st.removeName = nil, nil, false, false, nil
  st.removeKey, st.removeManual, st.removeWarning = nil, false, ""
  st.queue, st.acted, st.link, st.browseAsked, st.drawnFrame = nil, false, false, false, nil
  frameNo = 0
end

local function view(rows, store, extra)
  local a = { server = "Test server", available = true, browsed = true, rows = rows or {}, store = store or {},
    status = { text = "", error = false }, link = "", storeError = "", whyOff = "", browsing = false,
    inspecting = false, moving = false }
  for k, v in pairs(extra or {}) do a[k] = v end
  return { busy = false, addons = a }
end

-- One frame of the card. The client keeps only the last LoginDo of a frame, so only that one is recorded.
local function card(v)
  frameCall, events = nil, {}
  frameNo = frameNo + 1
  local r = addons.Card(v, 1, 30)
  if frameCall then calls[#calls + 1] = frameCall end
  frameCall = nil
  return r
end

local function balanced()
  for _, n in pairs(depth) do if n ~= 0 then return false end end
  return true
end

local function heads(m)
  local out = {}
  for _, e in ipairs(m.list) do if e.head then out[#out + 1] = e.head end end
  return table.concat(out, "|")
end

local function called(name)
  local out = {}
  for _, c in ipairs(calls) do if c[1] == name then out[#out + 1] = c end end
  return out
end

local function hasCall(name, arg)
  for _, c in ipairs(called(name)) do if arg == nil or c[2] == arg then return true end end
  return false
end

local function contains(list, text)
  for _, t in ipairs(list) do if t == text then return true end end
  return false
end

local function rowsFor(names)
  local out = {}
  for i, n in ipairs(names) do
    out[i] = { group = "installed", kind = "script", name = n, canUpdate = true, newVersion = "2.0" }
  end
  return out
end

local OFFER = { name = "autoloot", version = "1.2", kind = "script", source = "owner/autoloot", caps = {},
  needs = {}, key = "", blocked = "", notes = "", page = "" }

-- ---------------------------------------------------------------- groups and tabs
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "alpha", version = "1.0", switchable = true, enabled = true, author = "Ann" },
    { group = "manual", kind = "script", name = "beta", version = "0.1", switchable = true, enabled = true, description = "tracks xp" },
    { group = "server", kind = "plugin", name = "gamma", switchable = false },
  }
  local m = I.buildModel(view(rows).addons, "installed", "", "")
  check(heads(m) == "Installed|In your folders|From Test server", "installed groups: " .. heads(m))
  check(#m.items == 3, "three installed rows")
  check(m.byKey["installed:script:alpha"] ~= nil, "row key by group, kind and name")
  check(I.switchKey(rows[1]) == "alpha", "installed switch key is the name")
  check(I.switchKey(rows[2]) == "manual:script:beta", "manual switch key is manual:<kind>:<name>")
  check(I.switchKey(rows[3]) == "gamma", "server row's key is the name (it has no switch)")
end

-- ---------------------------------------------------------------- Updates groups and counts
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "ready1", canUpdate = true, newVersion = "2.0", state = "" },
    { group = "installed", kind = "script", name = "ask1", canUpdate = true, newVersion = "2.0", newCaps = { "net" } },
    { group = "installed", kind = "plugin", name = "look1", canUpdate = true, newVersion = "2.0", state = "modified" },
    { group = "installed", kind = "script", name = "gone", removalReason = "Replaced", removalKept = false },
    { group = "installed", kind = "script", name = "kept", removalReason = "Old", removalKept = true },
  }
  local a = view(rows).addons
  local sum = I.summarize(a)
  check(sum.updates == 4, "four rows to look at (the kept removal is not one)")
  check(#sum.ready == 1 and sum.ready[1].name == "ready1", "only ready1 is ready")
  check(sum.readyLabel == "Update all ready (1)", "Update all label: " .. sum.readyLabel)
  check(sum.labels.updates == "Updates (4)###updates", "Updates tab label")
  local m = I.buildModel(a, "updates", "", "")
  check(heads(m) == "Ready|Asks for more, needs your OK|Needs a look", "update groups: " .. heads(m))
  check(#m.items == 4, "four update rows in the list")
end

-- ---------------------------------------------------------------- Needs a look: blocked, failed, nothing to do
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "blocked1", canUpdate = false, newVersion = "2.0", state = "blocked" },
    { group = "installed", kind = "script", name = "failed1", canUpdate = true, newVersion = "", state = "failed" },
    { group = "installed", kind = "script", name = "nochange", canUpdate = false, newVersion = "" },
  }
  local a = view(rows).addons
  local m = I.buildModel(a, "updates", "", "")
  check(heads(m) == "Needs a look", "blocked and failed rows are in Needs a look: " .. heads(m))
  check(#m.items == 2, "a row with nothing to update is in no update group")
  check(I.summarize(a).updates == 2, "two rows to look at")
  st.tab = "updates"
  st.sel.updates = "installed:script:failed1"
  pressed = "Try again"
  card(view(rows))
  pressed = nil
  check(hasCall("addonUpdate", "failed1"), "Try again on a failed row calls addonUpdate")
  check(balanced(), "a card with Needs a look rows balances")
end
reset()
do
  local rows = { { group = "installed", kind = "script", name = "blocked1", canUpdate = false, newVersion = "2.0", state = "blocked" } }
  st.tab = "updates"
  st.sel.updates = "installed:script:blocked1"
  pressed = "Update"
  card(view(rows))
  pressed = nil
  check(not hasCall("addonUpdate"), "a blocked row offers no update, whatever is pressed")
end

-- ---------------------------------------------------------------- search and kind filter
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "alpha", author = "Ann" },
    { group = "installed", kind = "script", name = "beta", description = "tracks xp" },
    { group = "installed", kind = "plugin", name = "gamma" },
  }
  local a = view(rows).addons
  check(#I.buildModel(a, "installed", "ann", "").items == 1, "search reads the author")
  check(#I.buildModel(a, "installed", "xp", "").items == 1, "search reads the description")
  check(#I.buildModel(a, "installed", "", "plugin").items == 1, "kind filter")
  check(#I.buildModel(a, "installed", "zzz", "").items == 0, "no match is an empty list")
  -- the model is rebuilt when the search changes
  st.tab, st.query, st.kind = "installed", "", ""
  local first = I.currentModel(a)
  st.query = "beta"
  check(I.currentModel(a) ~= first, "a changed search rebuilds the list")
end

-- ---------------------------------------------------------------- missing contract fields
reset()
do
  local a = view({ { group = "installed", name = "bare" } }, { { source = "x/y", name = "Store item" } }).addons
  for _, tab in ipairs({ "installed", "find", "updates" }) do
    st.tab = tab
    local ok, err = pcall(addons.Card, { busy = nil, addons = a }, 1, 30)
    check(ok, "card with missing fields on " .. tab .. ": " .. tostring(err))
  end
  local ok, err = pcall(addons.Offer, { name = "x", version = "1" }, 1, 0)
  check(ok, "offer with missing fields: " .. tostring(err))
end

-- ---------------------------------------------------------------- the name is always beside a title
reset()
do
  local rows = { { group = "installed", kind = "script", name = "autoloot", title = "Auto Loot Helper with a long title",
    version = "1.2" } }
  card(view(rows))
  check(contains(drawn, "autoloot"), "the short name is drawn beside the title")
end

-- ---------------------------------------------------------------- the header's kind: a managed script, not a hosted one
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "managed1", managed = true, version = "1.0" },
    { group = "installed", kind = "hosted", name = "host1", managed = true, version = "1.0" },
  }
  st.sel.installed = "installed:script:managed1"
  card(view(rows))
  check(contains(drawn, "Managed add-on"), "a managed script's header says Managed add-on")
  reset()
  st.sel.installed = "installed:hosted:host1"
  card(view(rows))
  check(contains(drawn, "Hosted add-on"), "a hosted add-on's header says Hosted add-on")
  check(not contains(drawn, "Managed add-on"), "a hosted add-on is not called a managed script")
end

-- ---------------------------------------------------------------- Update all: ready rows only
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "ready1", canUpdate = true, newVersion = "2.0" },
    { group = "installed", kind = "script", name = "ask1", canUpdate = true, newVersion = "2.0", newCaps = { "net" } },
    { group = "installed", kind = "plugin", name = "look1", canUpdate = true, newVersion = "2.0", state = "modified" },
    { group = "installed", kind = "script", name = "gone", removalReason = "Replaced", removalKept = false },
  }
  st.tab = "updates"
  pressed = "Update all ready (1)"
  card(view(rows))
  pressed = nil
  for _ = 1, 3 do card(view(rows)) end
  local updates = called("addonUpdate")
  check(#updates == 1 and updates[1][2] == "ready1", "Update all touches only the ready row")
  check(not hasCall("addonInstall"), "Update all never installs")
end

-- ---------------------------------------------------------------- Update all: one name a frame, and the wait
reset()
do
  st.tab = "updates"
  pressed = "Update all ready (2)"
  card(view(rowsFor({ "r1", "r2" })))
  pressed = nil
  check(#called("addonUpdate") == 1 and calls[#calls][2] == "r1", "Update all sends the first ready row in its frame")
  for _ = 1, 10 do card(view(rowsFor({ "r1", "r2" }))) end
  check(#called("addonUpdate") == 1, "while r1 stays ready the queue waits; nothing more is sent")
  local busy = view(rowsFor({ "r2" }))
  busy.busy = true
  card(busy)
  check(#called("addonUpdate") == 1, "a busy view gets no next name")
  card(view(rowsFor({ "r2" })))
  check(#called("addonUpdate") == 2 and calls[#calls][2] == "r2", "when r1 has left the ready group, r2 goes")
  card(view({}))
  check(st.queue == nil, "the queue ends when its last name is gone")
end

-- ---------------------------------------------------------------- Update all: a row that never leaves ends the queue
reset()
do
  st.tab = "updates"
  pressed = "Update all ready (1)"
  card(view(rowsFor({ "stuck" })))
  pressed = nil
  for _ = 1, 200 do card(view(rowsFor({ "stuck" }))) end
  check(st.queue == nil, "a row that never leaves the ready group does not hold the queue")
  check(#called("addonUpdate") == 1, "and it is sent once")
end

-- ---------------------------------------------------------------- one action a frame: the queue waits for it
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "f1", canUpdate = true, newVersion = "", state = "failed" },
    { group = "installed", kind = "script", name = "r1", canUpdate = true, newVersion = "2.0" },
  }
  st.tab = "updates"
  st.sel.updates = "installed:script:f1"
  st.queue = { names = { "r1" }, waited = 0 }
  pressed = "Try again"
  card(view(rows))
  pressed = nil
  check(calls[#calls][1] == "addonUpdate" and calls[#calls][2] == "f1", "Try again is this frame's action")
  check(st.queue ~= nil and st.queue.names[1] == "r1", "the queue waits for a frame without an action")
  card(view(rows))
  check(calls[#calls][2] == "r1", "the next frame sends the queued name")
end

-- ---------------------------------------------------------------- Install only after a press on an offer
reset()
do
  card(view({}, {}, { offer = OFFER }))
  check(not hasCall("addonInstall"), "the offer alone installs nothing")
  pressed = "Install"
  card(view({}, {}, { offer = OFFER }))
  pressed = nil
  check(hasCall("addonInstall"), "Install on the offer calls addonInstall")
  check(st.pending == "installed", "after Install the Installed tab is shown next")
end
reset()
do
  -- a store item: Install asks for its look first (the install card), never installs
  local store = { { source = "owner/autoloot", name = "autoloot", kind = "script", state = "install", version = "1.2",
    description = "", author = "", worlds = "", caps = {}, needs = {} } }
  st.tab = "find"
  pressed = "Install"
  card(view({}, store))
  pressed = nil
  check(hasCall("addonStoreLook", "owner/autoloot"), "Install on a store item looks first")
  check(not hasCall("addonInstall"), "a store item never installs directly")
end

-- ---------------------------------------------------------------- switch keys and requiredHere
reset()
do
  local needed = { group = "installed", kind = "script", name = "needed", switchable = true, enabled = true, requiredHere = true }
  st.tab = "installed"
  switchResult = { value = false, changed = true }
  card(view({ needed }))
  check(not hasCall("addonEnabled"), "switching off a required add-on waits for confirmation")
  check(st.ask ~= nil and st.ask.key == "needed" and st.ask.on == false, "the question holds the key and the value")
  check(st.ask.question == "Test server requires needed. You cannot play there while it is off.",
    "the question names the add-on: " .. tostring(st.ask and st.ask.question))
  confirmAnswer = st.ask.id
  card(view({ needed }))
  check(hasCall("addonEnabled", "needed"), "the confirmed switch calls addonEnabled")
end
reset()
do
  local manual = { group = "manual", kind = "script", name = "beta", switchable = true, enabled = true, requiredHere = true }
  st.tab = "installed"
  switchResult = { value = false, changed = true }
  card(view({ manual }))
  check(not hasCall("addonEnabled"), "a manual required add-on waits for confirmation too")
  check(st.ask ~= nil and st.ask.key == "manual:script:beta", "the question carries the manual:<kind>:<name> key")
end
reset()
do
  local plain = { group = "installed", kind = "script", name = "plain", switchable = true, enabled = true, requiredHere = false }
  st.tab = "installed"
  switchResult = { value = false, changed = true }
  card(view({ plain }))
  check(hasCall("addonEnabled", "plain"), "a switch not required here is sent at once")
end

-- ---------------------------------------------------------------- Remove acts on the row it was asked about
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "a" },
    { group = "installed", kind = "script", name = "b" },
  }
  st.tab = "installed"
  st.sel.installed = "installed:script:b"
  pressed = "Remove"
  card(view(rows))
  pressed = nil
  check(st.removeName == "b", "Remove asks about the picked row")
  confirmAnswer = "##removeaddon"
  card(view(rows))
  check(hasCall("addonRemove", "b") and not hasCall("addonRemove", "a"), "the confirmed removal is for that row only")
end

-- ---------------------------------------------------------------- a hand-placed add-on: its Remove says what goes, Delete goes
reset()
do
  local warning = "beta.lua is deleted for good. This cannot be undone."
  local rows = {
    { group = "installed", kind = "script", name = "a" },
    { group = "manual", kind = "script", name = "beta", canRemove = true, removeWarning = warning },
  }
  st.tab = "installed"
  st.sel.installed = "manual:script:beta"
  pressed = "Remove"
  card(view(rows))
  pressed = nil
  check(st.removeManual == true and st.removeName == "beta", "Remove asks about the hand-placed row")
  confirmAnswer = "##removeaddon"
  card(view(rows))
  check(lastConfirm.id == "##removeaddon" and lastConfirm.note == warning and lastConfirm.action == "Delete",
    "its question shows the row's warning, and the button is Delete")
  check(hasCall("addonRemove", "manual:script:beta"), "the confirmed removal is sent with the manual key")

  -- Without canRemove there is no Remove at all.
  reset()
  rows[2].canRemove = false
  st.tab = "installed"
  st.sel.installed = "manual:script:beta"
  pressed = "Remove"
  card(view(rows))
  pressed = nil
  check(st.removeName == nil, "a hand-placed add-on that cannot go has no Remove")

  -- An installed add-on keeps today's question.
  reset()
  st.tab = "installed"
  st.sel.installed = "installed:script:a"
  pressed = "Remove"
  card(view(rows))
  pressed = nil
  confirmAnswer = "##removeaddon"
  card(view(rows))
  check(lastConfirm.action == "Remove" and lastConfirm.note == "Its own files go; files of yours in its folder (its settings) stay.",
    "an installed add-on keeps today's question and button")
end

-- ---------------------------------------------------------------- the card's size and balance on every path
reset()
do
  local rows = {
    { group = "installed", kind = "script", name = "alpha", version = "1.0", switchable = true, enabled = true },
    { group = "manual", kind = "script", name = "beta", version = "0.1", state = "modified" },
    { group = "installed", kind = "script", name = "ready1", canUpdate = true, newVersion = "2.0", state = "failed" },
  }
  local store = { { source = "owner/x", name = "x", kind = "script", state = "install", version = "1", description = "",
    author = "", worlds = "", caps = {}, needs = {} } }
  for _, tab in ipairs({ "installed", "find", "updates" }) do
    for _, w in ipairs({ 960, 500 }) do
      winW = w
      st.tab = tab
      card(view(rows, store))
      check(balanced(), "pushes, begins and wraps balance on " .. tab .. " at width " .. w)
    end
  end
  st.tab = "find"
  card(view(rows, store, { offer = OFFER }))
  check(balanced(), "pushes, begins and wraps balance with an offer")
end
reset()
do
  -- 300 high: the card takes 87 below the body (the text, the footer, the margin), so the body is 213
  ioH = 300
  card(view({ { group = "installed", kind = "script", name = "alpha" } }))
  check(childH["##addondetailpane"] == 213, "a 300 high screen gives the body 213 (the room under it taken away), not " .. tostring(childH["##addondetailpane"]))
  -- 250 high: 163 is less than the minimum, so the body is its minimum of 200
  ioH = 250
  card(view({ { group = "installed", kind = "script", name = "alpha" } }))
  check(childH["##addondetailpane"] == 200, "a short screen gives the body its minimum height, not " .. tostring(childH["##addondetailpane"]))
  ioH = 700
  card(view({ { group = "installed", kind = "script", name = "alpha" } }))
  check(childH["##addondetailpane"] == 430, "a tall screen gives the body its maximum height")
  winW = 500
  card(view({ { group = "installed", kind = "script", name = "alpha" } }))
  check(childH["##addonleft"] == 260, "a narrow card puts the details under a list of its own height")
  check(childH["##addondetailpane"] == 200, "a narrow card's details have a fixed height")
end

-- ---------------------------------------------------------------- a queue left from a card that was closed
reset()
do
  local rows = rowsFor({ "r1", "r2" })
  st.tab = "updates"
  pressed = "Update all ready (2)"
  card(view(rows))
  pressed = nil
  check(#called("addonUpdate") == 1, "the queue sent its first name")
  frameNo = frameNo + 3 -- the card was closed for a few frames
  card(view(rows))
  check(st.queue == nil, "a queue left from a closed card does not resume")
  check(#called("addonUpdate") == 1, "and nothing is sent when the card is opened again")
end

-- ---------------------------------------------------------------- Find: one fetch when shown unbrowsed
reset()
do
  st.tab = "find"
  local v = view({}, {}, { browsed = false, browsing = false })
  card(v)
  check(#called("addonBrowse") == 1, "Find opened unbrowsed sends exactly one addonBrowse")
  card(v)
  check(#called("addonBrowse") == 1, "not sent again while the view has not yet shown the fetch")
  v.addons.browsing = true
  card(v)
  check(#called("addonBrowse") == 1, "nothing is sent while browsing")
  v.addons.browsing = false
  v.addons.browsed = true
  card(v)
  card(v)
  check(#called("addonBrowse") == 1, "nothing is sent once browsed, and not again after a failure either")
end
reset()
do
  st.tab = "find"
  card(view({}, {}, { browsed = false, available = false }))
  check(#called("addonBrowse") == 0, "nothing is sent when the card is not available")
end
reset()
do
  for _, tab in ipairs({ "installed", "updates" }) do
    st.tab = tab
    card(view({}, {}, { browsed = false }))
    check(#called("addonBrowse") == 0, "no fetch is sent on " .. tab)
  end
end
reset()
do
  -- a click in the frame wins: the fetch waits for a frame without one
  st.tab = "find"
  pressed = "Cancel"
  card(view({}, {}, { browsed = false, offer = OFFER }))
  pressed = nil
  check(hasCall("addonCancel") and not hasCall("addonBrowse"), "a click in the frame wins over the fetch")
  card(view({}, {}, { browsed = false, offer = OFFER }))
  check(#called("addonBrowse") == 1, "the fetch goes in the next frame without a click")
end
reset()
do
  -- Refresh the list is shown after a failed or empty fetch (browsed is set both ways)
  st.tab = "find"
  pressed = "Refresh the list"
  card(view({}, {}, { browsed = true, browsing = false }))
  pressed = nil
  check(hasCall("addonBrowse", true), "Refresh the list asks for the list again")
end

-- ---------------------------------------------------------------- the review of a notice
reset()
do
  addons.ReviewPending()
  check(st.pending == "updates", "Review opens the Updates tab")
  check(st.sel.updates == nil, "Review picks the first pending row again")
end

-- ---------------------------------------------------------------- the link field writes its value
reset()
do
  st.link = true
  local wrote = card(view({}, {}, { link = "" }))
  check(wrote == false, "an unchanged link field writes nothing")
  check(not hasCall("addonLink"), "no addonLink while the field is untouched")
  check(balanced(), "the link field balances")
end

-- ---------------------------------------------------------------- Close is in the header, before the tabs
-- The header line has the one Close: it is reachable without scrolling, so it is drawn before the tab bar and the
-- footer, on every tab, with the link field open and with an offer shown.
local function closeFirst()
  local close, tabs, count = nil, nil, 0
  for i, e in ipairs(events) do
    if e == "button:Close" then close = close or i; count = count + 1 end
    if e == "tabs" then tabs = tabs or i end
  end
  return close ~= nil and tabs ~= nil and close < tabs and count == 1
end
local rowsForClose = { { group = "installed", kind = "script", name = "one", version = "1.0" } }
local storeForClose = { { name = "two", kind = "plugin", source = "owner/two", version = "2.0", state = "install" } }
for _, tab in ipairs({ "installed", "find", "updates" }) do
  reset()
  st.tab = tab
  card(view(rowsForClose, storeForClose))
  check(closeFirst(), "Close is drawn once, before the tabs, on the " .. tab .. " tab")
end
reset()
st.tab = "installed"
card(view(rowsForClose, storeForClose, { offer = OFFER }))
check(closeFirst(), "Close is drawn before the tabs while an offer is shown")
reset()
st.tab = "find"
st.link = true
card(view({}, storeForClose))
check(closeFirst(), "Close is drawn before the tabs while the link field is open")
reset()
pressed = "Close"
card(view(rowsForClose, storeForClose))
check(hasCall("addonsOpen", false), "pressing Close asks to close the card")
pressed = nil

-- ---------------------------------------------------------------- the layout round
-- The stand-in measures a text line as 14 high and a button as 10 wide plus 16 for its frame, so a frame is 24 high
-- (14 + 2 * 5) and an item gap is 7: a bar of one line is 24 high, of two lines 24 + 7 + 24.
reset()
do
  -- an offer's bar holds Install and Cancel; it is one line on a wide pane and two on a narrow one, and the text takes
  -- what the bar does not
  local offer = {}
  for k, v in pairs(OFFER) do offer[k] = v end
  card(view({}, {}, { offer = offer }))
  check(childH["##addonbar"] == 24, "an offer's bar is one line on a wide pane, not " .. tostring(childH["##addonbar"]))
  check(childH["##addondetailtext"] == 430 - 24 - 7, "the text above the bar takes the rest of the pane")
  ui.GetContentRegionAvail = function() return 30 end
  card(view({}, {}, { offer = offer }))
  ui.GetContentRegionAvail = function() return 400 end
  check(childH["##addonbar"] == 24 + 7 + 24, "an offer's bar is two lines when it does not fit, not " .. tostring(childH["##addonbar"]))
  check(childH["##addondetailtext"] == 430 - 55 - 7, "the text gives the room of the second line to the bar")
  check(childH["##addondetailpane"] == 430, "the pane keeps its height")
end
reset()
do
  -- nothing picked: there is no bar, so its child is not begun and the text takes the whole pane
  st.sel.installed = nil
  card(view({ { group = "server", kind = "plugin", name = "gamma" } }))
  check(childH["##addonbar"] == nil, "a row with no button has no bar")
  check(childH["##addondetailtext"] == 430, "with no bar the text takes the whole pane")
end
reset()
do
  -- the list's reserve is the search line and the gap under it (installed tab: no Update all)
  card(view({ { group = "installed", kind = "script", name = "alpha", version = "1.0" } }))
  check(childH["##addonlist"] == 430 - 24 - 7, "the list takes the pane less the search line, not " .. tostring(childH["##addonlist"]))
  st.tab = "updates"
  local rows = { { group = "installed", kind = "script", name = "ready1", version = "1.0", canUpdate = true, newVersion = "2.0" } }
  card(view(rows))
  local showAll = #st.summary.ready > 0
  check(showAll, "the Updates tab shows Update all for a ready row")
  check(childH["##addonlist"] == 430 - 24 - 7 - 7 - 24, "the list leaves room for the search line and Update all, not " .. tostring(childH["##addonlist"]))
end
reset()
do
  -- a switched-off add-on's tag is Off, on every server (it is not Off here)
  card(view({ { group = "installed", kind = "script", name = "alpha", version = "1.0", switchable = true, enabled = false } }))
  check(contains(drawn, "Off"), "a switched-off row is tagged Off")
  check(not contains(drawn, "Off here"), "the tag no longer says Off here")
end
reset()
do
  -- the update notice is shown once when the state text says the same words; a state text that says more stays
  local row = { group = "installed", kind = "script", name = "alpha", version = "1.0", canUpdate = true,
    newVersion = "2.0", stateText = "Version 2.0 is out." }
  st.sel.installed = "installed:script:alpha"
  card(view({ row }))
  local shown = 0
  for _, text in ipairs(drawn) do
    if text == "Version 2.0 is out." then shown = shown + 1 end
  end
  check(shown == 1, "the update notice is shown once, not " .. shown .. " times")
  row.stateText = "Version 2.0 is out, but you changed files of this one: updating replaces them."
  reset()
  st.sel.installed = "installed:script:alpha"
  card(view({ row }))
  check(contains(drawn, row.stateText), "a state text that says more is shown")
  check(contains(drawn, "Version 2.0 is out."), "and the notice above it stays")
end
reset()
do
  -- a list's lines: each is a dot (or a gold !) and its text, wrapped; a long line is drawn whole, not cut by BulletText
  local long = string.rep("run other commands (windows, options, /who, other plugins' commands) ", 3)
  local offer = {}
  for k, v in pairs(OFFER) do offer[k] = v end
  offer.needs = { long, "short" }
  card(view({}, {}, { offer = offer }))
  check(contains(drawn, long), "a long needs line is drawn as one wrapped text")
  check(contains(drawn, "short"), "a short needs line is drawn too")
  check(circles == 2, "each needs line has its dot, not " .. circles)
  reset()
  local strong = {}
  for k, v in pairs(OFFER) do strong[k] = v end
  strong.caps, strong.strongCaps = { "short" }, { "strong one" }
  card(view({}, {}, { offer = strong }))
  check(contains(drawn, "strong one"), "a strong cap is drawn in gold, as its text")
  check(circles == 1, "a strong cap has no dot; the ordinary cap has its dot, not " .. circles)
end
reset()
do
  -- an installed row: its check box is the row's height, so the row starts 5 (the frame padding) above the box's top
  cursorY = 40
  card(view({ { group = "installed", kind = "script", name = "alpha", version = "1.0", switchable = true, enabled = true } }))
  check(contains(setY, 35), "the row starts 5 above the box's top (y 35 from the cursor at 40), not " .. table.concat(setY, ","))
  cursorY = 0
end

return checks
