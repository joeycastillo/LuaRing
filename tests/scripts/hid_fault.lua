-- press Space, then die by div0: the fault path with a key held down.
power(1)
local ok = hid(0, 0, 0x2C)
local z = 0
local boom = 1 // z
