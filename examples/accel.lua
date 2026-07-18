-- accel.lua — live SC7A20 axes over the raw bus (the i2c arc flagship,
-- spec §3). Also the accel's living documentation: every register this
-- platform knows about the part is written here, in script.
-- Tap cycles X -> Y -> Z; ~30 Hz display; values in centi-g (X-100 =
-- -1.00 g), so a resting gravity axis always fits the 5-glyph panel
-- ("X-1024" in raw counts would truncate to a misleading "X-102").
local AXES = "XYZ"
local axis = 0

-- CTRL_REG1 0x20 <- 0x47: ODR 50 Hz (above the display rate), XYZ on.
-- CTRL_REG4 0x23 <- 0x80: BDU — an axis's L/H pair stays coherent
-- across our two single-byte reads (why raw reads aren't a compromise).
local ok = i2c_write(0x18, 0x20, 0x47)
if ok then ok = i2c_write(0x18, 0x23, 0x80) end
power(1)
if not ok then
  show("noacc")                  -- the bus isn't there: say so (spec §3)
  while true do sleep(FOREVER) end
end

while true do
  local g = poll_gesture()
  while g ~= NONE do             -- drain per step, face.lua-style
    if g == TAP then axis = (axis + 1) % 3 end
    g = poll_gesture()
  end
  local lo = i2c_read(0x18, 0x28 + 2 * axis)   -- OUT_<axis>_L
  local hi = i2c_read(0x18, 0x29 + 2 * axis)   -- OUT_<axis>_H
  if lo < 0 then
    show(sub(AXES, axis, 1) .. " Err")
  elseif hi < 0 then
    show(sub(AXES, axis, 1) .. " Err")
  else
    local v = hi * 256 + lo
    if v >= 32768 then v = v - 65536 end       -- sign
    v = v * 100 // 16384                       -- left-justified ±2g -> centi-g
    show(sub(AXES, axis, 1) .. v)              -- "Z100" / "Y-13"
  end
  sleep(33)
end
