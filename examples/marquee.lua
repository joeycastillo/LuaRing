-- marquee.lua — the loop too dangerous for C.
-- Deleted from the C supervisor in 3b as the one unbounded loop in the
-- radio's critical path; back through the front door as a sandboxed
-- guest. The trailing spaces are the wrap gap.
local banner = "HELLO RING   "
local n = len(banner)
local off = 0
power(1)
while true do
  show(sub(banner, off, 5))         -- 5-char cyclic window
  off = (off + 1) % n
  sleep(400)
end
