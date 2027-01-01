-- Shared between the two Options windows. The client owns the presets, thresholds and alert settings.
local R = {
  presets = { "Disabled", "Essential", "Balanced", "Immersive", "Custom" },
  events = {
    { "health", "Low health" },
    { "low_mana", "Low mana" },
    { "interrupt", "Cast interrupted" },
    { "fizzle", "Spell fizzled" },
    { "crowd_control", "Crowd control" },
    { "attacked", "First hit after 8s unharmed" },
    { "group_health", "Group member low on health" },
    { "group_invite", "Group invitation" },
    { "raid_invite", "Raid invitation" },
    { "tell", "Incoming tell" },
    { "resurrection", "Resurrection offer" },
    { "level", "Level gained" },
    { "achievement", "Achievement completed" },
    { "rare_loot", "Artifact looted" },
    { "fishing", "Fish caught" },
  },
}
for _, event in ipairs(R.events) do
  event.key = "rumble_" .. event[1]
  event.strength = event.key .. "_intensity"
end

local result, tested, expires
function R.test()
  local pad = hs.UI.gamepad
  local _, name = pad.Connected()
  tested = name
  result = pad.Rumble(0.6, 0.6, 200) and "Test sent" or "Test failed"
  expires = ui.Clock() + 3
  ui.RedrawIn(0)
end

function R.status()
  local pad = hs.UI.gamepad
  local connected, name = pad.Connected()
  local reason
  if not connected then reason = "No controller"
  elseif pad.Setting("rumble_supported") ~= 1 then reason = "Vibration unsupported"
  elseif pad.Setting("enabled") == 0 then reason = "Gamepad is off"
  elseif pad.Setting("rumble") == 0 then reason = "Rumble is off"
  elseif pad.Setting("rumble_intensity") == 0 then reason = "Strength is zero" end
  if result then
    local left = expires - ui.Clock()
    if reason or name ~= tested or left <= 0 then result = nil else ui.RedrawIn(left) end
  end
  return connected and (name ~= "" and name or "Connected") or "None", reason or result or "Ready", not reason
end

return R
