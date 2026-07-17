-- test fixture: wake both devices, then park — the quiesce target for
-- quit/swap. Also the hw quiesce-drill payload (tests/hw/i2c_smoke.cmds).
-- The p30() line is the builtin's pipe-level coverage (spec §8 layer 1).
local a = i2c_write(0x18, 0x20, 0x57)
local b = i2c_write(0x44, 0x01, 0xFF)
local p = p30()
power(1)
show("AWAKE")
while true do sleep(FOREVER) end
