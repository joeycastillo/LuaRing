-- media.lua — the consumer-control recipe (slot 1, 16-bit usage LE):
-- tap = play/pause (0x00CD). Next 0x00B5, prev 0x00B6, vol +/- 0xE9/0xEA.
power(1)
show("PLAY")
while true do
  local g = poll_gesture()
  while g ~= NONE do
    if g == TAP then
      local ok = hid(1, 0xCD, 0x00)
      ok = hid(1, 0, 0)
    end
    g = poll_gesture()
  end
  sleep(FOREVER)
end
