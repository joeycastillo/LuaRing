-- accel.lua — live SC7A20 axes over the raw bus (the i2c arc flagship,
-- spec §3). Also the accel's living documentation: every register this
-- platform knows about the part is written here, in script.
-- Tap cycles X -> Y -> Z; ~30 Hz display; values in centi-g (X-100 =
-- -1.00 g), so a resting gravity axis always fits the 5-glyph panel
-- ("X-1024" in raw counts would truncate to a misleading "X-102").
local AXES = "XYZ"
local axis = 0

-- CTRL_REG1 0x20 <- 0x47: ODR 50 Hz (above the display rate), XYZ on.
-- CTRL_REG4 0x23 <- 0x00: FS=±2g, plain mode, NO BDU. This part's quirk
-- (bench 2026-07-18, on-finger): the output bank 0x28..0x2D refreshes
-- ONLY when a read touches OUT_X_L (0x28) — an axis pair read alone is
-- accurate when first selected, then pins forever (the original "only
-- one axis updates" report). BDU neither causes nor fixes it, so we run
-- without it; the same quirk means no new sample can land between our
-- single-byte reads, so pairs stay coherent for free.
local ok = i2c_write(0x18, 0x20, 0x47)
if ok then ok = i2c_write(0x18, 0x23, 0x00) end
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
  local lo = i2c_read(0x18, 0x28)              -- bank-head touch = refresh
  local hi = i2c_read(0x18, 0x29)
  if axis ~= 0 then                            -- then the selected pair
    lo = i2c_read(0x18, 0x28 + 2 * axis)       -- OUT_<axis>_L
    hi = i2c_read(0x18, 0x29 + 2 * axis)       -- OUT_<axis>_H
  end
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
