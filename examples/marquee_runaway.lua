-- marquee_runaway.lua — the marquee with the sleep removed: a runaway
-- guest, on purpose. It burns its op budget forever (the battery is the
-- author's to spend, invariant 2) while the slicer keeps handing the
-- radio back to the supervisor (D7). tests/marquee_runaway.cmds proves
-- the console stays live under it; the 5 s abort hold takes the ring back.
local banner = "HELLO RING   "
local n = len(banner)
local off = 0
power(1)
while true do
  show(sub(banner, off, 5))
  off = (off + 1) % n
end
