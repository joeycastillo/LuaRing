-- react to the link: ble_event() feeds what ble() polls — the ANCS
-- queue shape proven against the ladder producer (B12 amendment).
power(1)
show("go")
while true do
  local e = ble_event()
  while e >= 0 do
    if e >= 3 then show("go") end
    if e < 3 then show("lost") end
    e = ble_event()
  end
  sleep(FOREVER)
end
