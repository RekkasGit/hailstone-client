-- One search follows the player between frames. The query is separate from every
-- chat draft. Keep only the visible page and a stable key for the message being read.
local chat = hs.UI.chat
local F = {}
local T, C, hud

function F.Init(frames)
  hud, T, C = frames, frames.T, frames.T.color
end

function F.Reset()
  F.owner, F.target, F.query, F.rows, F.cache = nil, nil, nil, nil, nil
  F.visible, F.focus, F.raise, F.version, F.demo, F.step = false, nil, nil, nil, nil, nil
  F.expired, F.editing, F.labelTarget, F.labelTotal = nil, nil, nil, nil
end

local function showList()
  F.visible, F.focus, F.target = true, true, nil
  ui.Invalidate()
end

function F.Open(slot, query, jump)
  F.Reset()
  F.owner, F.query, F.rows, F.cache = slot, query or "", {}, {}
  F.index, F.total, F.demo = 1, 0, jump
  showList()
end

local function close()
  if F.target then F.visible, F.focus = false, nil else F.Reset() end
  ui.Invalidate()
end

local function icon(id, x, y, s, tip, lit)
  local hit = T.Hit(id, x, y, x + 20*s, y + 20*s, false)
  local over = ui.IsItemHovered()
  if over then ui.SetTooltip(tip) end
  local c = (lit or over) and C.accent or C.muted
  if over or lit then ui.DrawRectFilled(x, y, x+20*s, y+20*s, c[1],c[2],c[3],0.13,4*s) end
  return hit, c
end

local function stroke(x, y, dx, dy, color, s)
  ui.DrawLine(x, y, x+dx*s, y+dy*s, color[1],color[2],color[3],1,1.5*s)
end

function F.Button(slot, x, y, s, rolled)
  local opened = F.owner == slot and F.visible and not rolled
  local hit, c = icon("##chatfind", x, y, s, "Search chat", opened)
  ui.DrawCircle(x+8.5*s, y+8.5*s, 4.8*s, c[1],c[2],c[3],1,1.5*s)
  stroke(x+12*s, y+12*s, 4, 4, c, s)
  if hit then
    if opened then close()
    else
      if rolled then hud.SetRolled("Chat"..slot, false) end
      if F.owner == slot then showList() else F.Open(slot) end
    end
  end
  return ui.IsItemHovered()
end

-- Read by revision, refilling the same records. Never keep a row as a jump target:
-- its fields may belong to another tab after the next read.
local function refresh(limit)
  local first = ((F.index-1) // limit) * limit + 1
  if F.first ~= first or F.limit ~= limit then F.version = nil end
  F.first, F.limit = first, limit
  local target = F.target
  local v, rows, total, position = chat.Search(F.query, F.version, F.rows, first, limit,
    target and target.serial, target and target.seq, target and target.part)
  if not rows then return end
  F.version, F.total = v, total
  if target and not position then
    F.target, F.expired = nil, total == 0
  elseif total > 0 then
    F.expired = nil
  end
  F.index = math.max(1, math.min(position or F.index, total))
  if F.index < first or F.index >= first + limit then
    F.first = ((F.index-1) // limit) * limit + 1
    F.version = chat.Search(F.query, nil, F.rows, F.first, limit)
  end
end

local function jump(index)
  if F.total == 0 then return end
  F.index = (index - 1) % F.total + 1
  if F.index < F.first or F.index >= F.first + F.limit then
    F.target = nil
    refresh(F.limit)
  end
  local r = F.rows[F.index - F.first + 1]
  if not r then return end
  local owner, tab, line, part = chat.Jump(r.serial, r.seq, r.part)
  if not owner then
    F.expired, F.target, F.version = true, nil, nil
  else
    local name = "Chat"..owner
    if hud.Rolled(name) then hud.SetRolled(name, false) end
    F.target = { serial=r.serial, seq=r.seq, part=part, tab=tab, line=line, frame=ui.MemoFrame(),
      text=r.text, start=r.start }
    F.owner, F.focus, F.raise, F.expired = owner, true, true, nil
  end
  ui.Invalidate()
end

local function arrow(x, y, s, up, tip)
  local hit, c = icon(up and "##newer" or "##older", x, y, s, tip)
  local d = up and 3 or -3
  stroke(x+6*s, y+(10+d/2)*s, 4, -d, c, s)
  stroke(x+10*s, y+(10-d/2)*s, 4, d, c, s)
  return hit
end

-- Keep the term in the snippet even if the sentence starts far to its left.
local function snippet(r, space, s)
  local text = r.text:gsub("[\r\n]", " ")
  local first = r.start
  local prefix = text:sub(1,first-1)
  if ui.CalcTextSize(prefix) > space * 0.62 then
    local at = math.max(1,first-math.floor(space/(18*s)))
    while at < first and text:byte(at) & 0xc0 == 0x80 do at = at + 1 end
    prefix = "..."..text:sub(at,first-1)
  end
  local visible = T.Fit(prefix..text:sub(first), space, T.font.small)
  local left = ui.CalcTextSize(prefix)
  return visible, left, ui.CalcTextSize(visible:sub(1,#prefix+#F.query))
end

local function results(x, y, w, h, s, rowH)
  if F.total == 0 or F.expired then
    local msg = F.expired and "That message is no longer available." or "No matches in any tab"
    T.Text(x+w/2, y+(h-14*s)/2, msg, C.chatText, T.font.small, "center")
    return
  end
  local timeW = w > 300*s and 46*s or 0
  local tabW = math.min(95*s,w*0.21)
  local left = x+timeW+tabW+6*s
  local space = x+w-left-19*s
  local _, th = ui.CalcTextSize("Ag")
  ui.PushClipRect(x, y, x+w, y+h, true)
  for i,r in ipairs(F.rows) do
    local n = F.first+i-1
    local top = y+(i-1)*rowH
    local cache = F.cache[i]
    if not cache then cache = {}; F.cache[i]=cache end
    if cache.serial ~= r.serial or cache.seq ~= r.seq or cache.part ~= r.part or cache.tab ~= r.tab or cache.text ~= r.text
        or cache.space ~= space or cache.query ~= F.query or cache.th ~= th then
      -- A new message between press and release must not steal the click.
      cache.serial, cache.id = r.serial, "##match:"..r.serial..":"..r.seq..":"..r.part
      cache.seq, cache.part, cache.tab, cache.text = r.seq, r.part, r.tab, r.text
      cache.space, cache.query, cache.th = space, F.query, th
      cache.title = T.Fit(r.tab,tabW-6*s,T.font.small)
      cache.label, cache.lo, cache.hi = snippet(r,space,s)
    end
    local hit = T.Hit(cache.id,x,top,x+w,top+rowH,false)
    local over = ui.IsItemHovered()
    if over then ui.SetTooltip(r.tab.."  "..r.time.."\n"..r.text) end
    local cy = top+(rowH-th)/2
    if over or F.index == n then
      ui.DrawRectFilled(x,top,x+w,top+rowH,0.48,0.78,1,over and 0.23 or 0.14)
      ui.DrawRectFilled(x,top,x+2*s,top+rowH,0.48,0.78,1,1)
    end
    if timeW > 0 then ui.DrawText(x+6*s,cy,0.66,0.73,0.83,1,r.time) end
    local rgb = r.color
    ui.DrawText(x+timeW+6*s,cy,math.max(0.38,(rgb>>16&255)/255),
      math.max(0.48,(rgb>>8&255)/255),math.max(0.46,(rgb&255)/255),1,cache.title)
    ui.DrawRectFilled(left+cache.lo,cy,left+cache.hi,cy+th,1,0.68,0.1,0.35,2*s)
    ui.DrawText(left,cy,0.93,0.95,0.98,1,cache.label)
    ui.DrawText(x+w-13*s,cy,0.65,0.80,0.94,1,">")
    if hit then jump(n); break end
  end
  ui.PopClipRect()
end

local inputOpts = { history = function(older) F.step = older and -1 or 1 end }

-- Return true when the result list takes the place of the normal output.
function F.Draw(slot, x, y, width, height, s)
  local right, barH = x+width, 29*s
  local target = F.target
  local small = width < 345*s
  local reserved = (target and (small and 129 or 186) or (small and 102 or 166))*s
  local field = math.max(48*s,width-reserved)
  ui.PushFont(T.font.small)
  local _, th = ui.CalcTextSize("Ag")
  ui.SetCursorScreenPos(x, y)
  if F.focus and not ui.IsMouseDown(ui.Mouse.Left) then ui.SetKeyboardFocusHere(); F.focus = nil end
  ui.SetNextItemWidth(field)
  ui.PushStyleVar(ui.StyleVar.FramePadding,6*s,math.max(1,(barH-5*s-th)/2))
  local q, enter = ui.InputText("##chatsearch",F.query,256,ui.InputTextFlags.EnterReturnsTrue,inputOpts)
  local editing = ui.IsItemActive()
  ui.PopStyleVar()
  if editing then ui.CaptureKeyboard() end
  if F.query == "" and not editing then T.Text(x+6*s,y+4*s,"Search chat",C.muted,T.font.small) end
  local wasEditing = F.editing
  F.editing = editing
  if (editing or wasEditing) and ui.IsKeyPressed(ui.Key.Escape) then
    if target then showList() else close() end
    ui.PopFont()
    return false
  end
  if q ~= F.query then
    F.query, F.index, F.version, F.target, F.expired = q, 1, nil, nil, nil
  end
  local rowH = math.max(23*s,th+6*s)
  local limit = math.max(1,math.min(128,math.floor((height-barH)/rowH)))
  refresh(limit)
  local page = F.total > limit
  local btnY = y+(barH-5*s-20*s)/2
  local quit, c = icon("##endsearch",right-20*s,btnY,s,"Close search")
  stroke(right-14*s,btnY+6*s,8,8,c,s)
  stroke(right-14*s,btnY+14*s,8,-8,c,s)
  local move = F.step
  F.step = nil
  if page and not target and ui.IsWindowHovered() and ui.IsMouseHoveringRect(x,y+barH,right,y+height) then
    local wheel = ui.GetIO().wheel or 0
    if wheel ~= 0 then move = wheel > 0 and -limit or limit end
  end
  if target or page then
    if arrow(right-62*s,btnY,s,true,target and "Newer match" or "Previous page") then move = target and -1 or -limit end
    if arrow(right-42*s,btnY,s,false,target and "Older match" or "Next page") then move = target and 1 or limit end
  end
  if target then
    local bx = x+field+4*s
    local label = small and "<" or "< Results"
    local back = T.Hit("##results",bx,y,bx+(small and 18 or 62)*s,y+barH-4*s,false)
    if ui.IsItemHovered() then ui.SetTooltip("Back to results") end
    T.Text(bx+3*s,y+(barH-5*s-th)/2,label,C.accent,T.font.small)
    if back then showList() end
  end
  if F.labelTotal ~= F.total or F.labelIndex ~= F.index or F.labelTarget ~= target or F.labelSmall ~= small
      or F.labelPage ~= page or F.blank ~= (q=="") then
    F.blank = q==""
    F.labelTotal,F.labelIndex,F.labelTarget,F.labelSmall,F.labelPage = F.total,F.index,target,small,page
    if target or page then F.label = F.index.."/"..F.total
    elseif q == "" then F.label = "All tabs"
    else F.label = (small and "" or "All tabs  ·  ")..F.total..(F.total==1 and " match" or " matches") end
  end
  T.Text(right-((target or page) and 66 or 25)*s,y+(barH-5*s-th)/2,F.label,C.muted,T.font.small,"right")
  local list = not F.target and q ~= ""
  if quit then
    close()
  elseif F.demo or enter or move then
    local idx = F.index+(move or (target and 1 or 0))
    if F.demo or enter or target then
      jump(idx)
      if enter and F.total == 0 then F.focus = true end
    elseif F.total > 0 then
      F.index = math.max(1,math.min(idx,F.total))
      if math.abs(move)==limit then F.index = math.max(1,math.min(F.first+move,F.total)) end
      refresh(limit)
    end
    F.demo = nil
  end
  if not quit and list and not F.target then results(x,y+barH,width,height-barH,s,rowH) end
  ui.PopFont()
  return list or F.owner ~= slot
end

function F.Live(x, y, w, h, s)
  local hit = T.Hit("##live",x,y,x+w,y+h,false)
  local c = C.accent
  ui.DrawRectFilled(x,y,x+w,y+h,c[1],c[2],c[3],ui.IsItemHovered() and 0.29 or 0.15,4*s)
  local _, th = T.TextSize("Ag",T.font.small)
  T.Text(x+w/2,y+(h-th)/2,"Back to live",c,T.font.small,"center")
  if hit then F.Reset(); ui.Invalidate() end
  return hit
end

return F
