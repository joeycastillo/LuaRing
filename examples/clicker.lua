-- clicker.lua — the BLE arc POC: the ring as a presentation clicker.
-- Tap = next slide (PageDown 0x4E), long tap = previous (PageUp 0x4B).
-- The usage table lives HERE, in script (spec B3): keyboard usage IDs
-- are the new register map. Modifiers ride byte a: hid(0, 0x08, 0x19)
-- would be Cmd+V.
power(1)
-- Arm the HID identity on startup so the keyboard is presented for the
-- whole session, not lazily on the first click. Any BLE syscall arms it
-- (9.5): while a HID guest runs the ring advertises HID; on exit it reverts
-- to console and drops the host (the trapdoor).
local ready = ble()
show("CLICK")
while true do
  local g = poll_gesture()
  while g ~= NONE do
    local key = 0
    if g == TAP then key = 0x4E end
    if g == LONG_TAP then key = 0x4B end
    if key ~= 0 then
      if not hid(0, 0, key) then show("no bt") end
      local up = hid(0, 0, 0)
    end
    g = poll_gesture()
  end
  sleep(FOREVER)
end
