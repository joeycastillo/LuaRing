-- the ladder as UX: scripts branch on ble() without bitwise ops (B3).
power(1)
if ble() >= 3 then show("go") end
if ble() < 3 then show("wait") end
while true do sleep(FOREVER) end
