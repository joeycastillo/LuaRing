-- one keyboard click per tap: PageDown down, then up (the recipe shape
-- every clicker inherits; usage IDs live in script — spec B3).
power(1)
show("hid")
while true do
  local g = poll_gesture()
  while g ~= NONE do
    if g == TAP then
      local ok = hid(0, 0, 0x4E)
      ok = hid(0, 0, 0)
    end
    g = poll_gesture()
  end
  sleep(FOREVER)
end
