-- Autosave: writes modified buffers that have a file name 2 seconds after you
-- stop typing. Drop this file in ~/.config/neonano/plugins/
local delay_ms = 2000
local timers = {}

nn.on("BufChanged", function(buf)
  if not nn.path(buf) then return end
  if timers[buf] then nn.cancel(timers[buf]) end
  timers[buf] = nn.defer(delay_ms, function()
    timers[buf] = nil
    if nn.buf() == buf and nn.modified(buf) then
      nn.action("save")
    end
  end)
end)

nn.on("BufClose", function(buf)
  if timers[buf] then nn.cancel(timers[buf]); timers[buf] = nil end
end)
