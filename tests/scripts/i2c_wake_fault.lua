-- test fixture: wake the accel, then trap (quiesce on fault).
local a = i2c_write(0x18, 0x20, 0x57)
local z = 0
local x = 1 // z
