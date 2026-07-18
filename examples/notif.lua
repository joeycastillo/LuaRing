-- notif.lua — the ANCS dress rehearsal (spec §2/§7): the console `text`
-- verb stands in for the future notification transport; everything the
-- script does — poll a flag, mint the text, marquee it, tap dismisses —
-- is the real API shape ANCS will inherit.
power(1)
show("idle")
local off = 0
local dead = false
while true do
  if text_ready() then
    dead = false
    off = 0
  end
  local g = poll_gesture()
  while g ~= NONE do
    if g == TAP then
      dead = true
      show("idle")
    end
    g = poll_gesture()
  end
  if dead then
    sleep(FOREVER)
  else
    local msg = get_text()          -- re-minted every step: scratch-safe
    local n = len(msg)
    if n == 0 then
      sleep(FOREVER)
    elseif n <= 5 then
      show(msg)
      sleep(FOREVER)
    else
      show(sub(msg, off, 5))
      off = (off + 1) % n
      sleep(250)
    end
  end
end
