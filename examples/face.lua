-- face.lua — the watch face as a script.
-- Byte-parity with src/guest/face.c: same pages, same auto-off, same
-- minute-tick scheduling, same battery right-alignment, same "SR08"
-- text fallback, same gesture-drain-per-step. If the display bytes ever
-- differ from the C face's, the bug is here or in the VM.
local TIME, DATE, BATT, TEXT = 0, 1, 2, 3
local TIMEOUT = 10000
local page, on, last = TIME, 1, millis()

local function pad2(n)              -- 7 -> "07"
  if n < 10 then return "0" .. n end
  return "" .. n
end

local function battpad(mv)          -- the C face right-aligns: " 3820"
  local s = "" .. mv
  while len(s) < 5 do
    s = " " .. s
  end
  return s
end

local function render()
  if     page == TIME then show(pad2(hour())  .. " " .. pad2(minute()))
  elseif page == DATE then show(pad2(month()) .. " " .. pad2(day()))
  elseif page == BATT then show(battpad(battery()))
  elseif page == TEXT then
    local t = get_text()
    if len(t) == 0 then t = "SR08" end
    show(t)
  end
end

power(1)  render()

while true do
  local g = poll_gesture()
  while g ~= NONE do                -- drain the queue, like the C face
    if     on == 0        then on = 1  page = TIME  power(1)
    elseif g == LONG_TAP  then on = 0  power(0)
    else                       page = (page + 1) % 4
    end
    last = millis()
    g = poll_gesture()
  end

  if text_ready() then
    if on == 0 then on = 1  power(1) end
    page = TEXT
    last = millis()
  end

  local nap = FOREVER
  if on == 1 then
    if millis() - last >= TIMEOUT then
      on = 0  power(0)              -- auto-off; redraws never reset it
    else
      render()
      nap = TIMEOUT - (millis() - last)
      if page == TIME then
        local tick = (60 - second()) * 1000
        if tick < nap then nap = tick end
      end
    end
  end
  sleep(nap)
end
