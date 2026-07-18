-- fire 5 sends in one slice; count the accepted ones. With the wire
-- held, the cap (2) accepts exactly two — backpressure is a value (B5).
power(1)
local n = 0
local i = 0
while i < 5 do
  if hid(0, 0, 4) then n = n + 1 end
  i = i + 1
end
show("n" .. n)
while true do sleep(FOREVER) end
