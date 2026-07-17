-- test fixture: WHO_AM_I over the raw bus, shown as decimal.
-- 0x11 -> "17"; a bus condition -> "-1" (S4: values, not traps).
local v = i2c_read(0x18, 0x0F)
power(1)
show("" .. v)
while true do sleep(FOREVER) end
