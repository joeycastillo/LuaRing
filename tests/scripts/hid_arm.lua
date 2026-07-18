-- arm HID on startup: the first ble() call presents the HID identity.
power(1)
local r = ble()
show("arm")
while true do sleep(FOREVER) end
