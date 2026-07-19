-- typetest.lua — HID delivery proof. Tap types the letter 'a' (HID usage
-- 0x04), a VISIBLE character, unlike the clicker's PageDown/PageUp (nav
-- keys that do nothing in a text field). If 'a' appears on tap, HID
-- delivery works and the clicker just needed Keynote; if not, it's a real
-- report-delivery bug.
power(1)
ble()                       -- arm the HID identity (present the keyboard)
show("TYPE")
while true do
  local g = poll_gesture()
  while g ~= NONE do
    if g == TAP then
      if not hid(0, 0, 0x04) then show("no bt") end   -- 0x04 = keyboard 'a'
      hid(0, 0, 0)                                     -- release
    end
    g = poll_gesture()
  end
  sleep(FOREVER)
end
