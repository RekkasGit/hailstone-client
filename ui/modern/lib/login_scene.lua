-- Pure layout helpers for the login screen's character scene (ui/modern/login.lua): the area free of cards passed to
-- the client (hs.LoginSet "sceneArea"), the crest's place, the "Log in once to see this character here" note, the
-- sign-in card's width when it stands at the left and how many character rows fit.
-- Design sizes are multiplied by the UI scale s; rectangles are screen pixels {x0, y0, x1, y1}.
local LS = {}

local function overlap(a, b)
  return a.x0 < b.x1 and b.x0 < a.x1 and a.y0 < b.y1 and b.y0 < a.y1
end

-- The place behind the sign-in card when it stands at the left (margin 16, gap 18, the card signInW wide), from top to
-- the bottom margin. nil when the place is narrower than 180 or shorter than 220 (times s).
function LS.Area(io, s, signInW, top)
  local margin, gap = 16 * s, 18 * s
  local x0 = margin + signInW * s + gap
  local y0 = top
  local x1 = io.width - margin
  local y1 = io.height - margin
  if x1 - x0 < 180 * s or y1 - y0 < 220 * s then return nil end
  return { x0 = x0, y0 = y0, x1 = x1, y1 = y1 }
end

-- The sign-in card's design width when it stands at the left: 550 when the free place beside it exists and is at
-- least half the window wide; otherwise the normal width (440).
function LS.CardWidth(io, s, normal, top)
  local wide = 550
  local area = LS.Area(io, s, wide, top)
  if area and area.x1 - area.x0 >= io.width / 2 then return wide end
  return normal
end

-- The characters list's rows: as many as fit in `room` at `step` each, at most n and at least 1 (0 when n is 0).
function LS.ListRows(n, room, step)
  return math.min(n, math.max(1, math.floor(room / step)))
end

-- The crest at the bottom right: 13% of the smaller of the window's width and its 16:9 height, 1.6% from the right and
-- 1.2% from the bottom of the window's width. nil when narrower than 56 or when it (with 8*s of space) touches a card.
function LS.Crest(io, s, rects)
  local w = 0.13 * math.min(io.width, io.height * 16 / 9)
  if w < 56 then return nil end
  local x1 = io.width - 0.016 * io.width
  local y1 = io.height - 0.012 * io.width
  local rect = { x0 = x1 - w, y0 = y1 - w, x1 = x1, y1 = y1 }
  local pad = 8 * s
  local spaced = { x0 = rect.x0 - pad, y0 = rect.y0 - pad, x1 = rect.x1 + pad, y1 = rect.y1 + pad }
  for _, card in ipairs(rects or {}) do
    if overlap(spaced, card) then return nil end
  end
  return rect
end

-- The note at the bottom right, margin 16*s. When it touches a card it moves above or below that card (8*s away);
-- nil when neither fits inside the window's height or it still touches a card there.
function LS.Note(io, s, textW, textH, rects)
  local margin, gap = 16 * s, 8 * s
  local x1 = io.width - margin
  local x0 = x1 - textW
  if x0 < margin then return nil end
  local function touches(rect)
    for _, card in ipairs(rects or {}) do
      if overlap(rect, card) then return true end
    end
    return false
  end
  local base = { x0 = x0, y0 = io.height - margin - textH, x1 = x1, y1 = io.height - margin }
  if not touches(base) then return base end
  for _, card in ipairs(rects or {}) do
    if overlap(base, card) then
      local above = { x0 = x0, y0 = card.y0 - gap - textH, x1 = x1, y1 = card.y0 - gap }
      if above.y0 >= 0 and not touches(above) then return above end
      local below = { x0 = x0, y0 = card.y1 + gap, x1 = x1, y1 = card.y1 + gap + textH }
      if below.y1 <= io.height and not touches(below) then return below end
    end
  end
  return nil
end

return LS
