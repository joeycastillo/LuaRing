-- mouse.lua — the ring as a tilt mouse (slots 2/3, the B3 growth rows).
-- Gravity on two accel axes becomes relative pointer motion: tap = left
-- click, long tap = right click. WHICH axis is screen-X (and which way
-- is up) is the open bench question — flip MAPX/MAPY/INVX/INVY after
-- the first wear test; everything tunable lives in this block.
local MAPX = 0       -- accel axis driving screen-X: 0=X 1=Y 2=Z
local MAPY = 1       -- accel axis driving screen-Y
local INVX = 0       -- 1 = flip that screen direction
local INVY = 0
local DEAD = 8       -- centi-g of tilt that still count as "flat"
local GAIN = 5       -- centi-g per pixel-per-frame past the deadzone
local MAXV = 15      -- per-frame step clamp (radio kindness)

-- Same part, same quirk as accel.lua: CTRL_REG1 <- 0x47 (ODR 50 Hz, XYZ
-- on), CTRL_REG4 <- 0x00 (±2g, no BDU). The OUT bank 0x28..0x2D
-- refreshes only when a read touches OUT_X_L (0x28), so every frame
-- reads axis 0 first and the later pairs stay coherent for free.
local ok = i2c_write(0x18, 0x20, 0x47)
if ok then ok = i2c_write(0x18, 0x23, 0x00) end
power(1)
if not ok then
  show("noacc")                  -- the bus isn't there: say so (spec §3)
  while true do sleep(FOREVER) end
end
local ready = ble()  -- arm the HID identity for the whole session (9.5)

function axis_cg(n)  -- one axis in centi-g; -1000 = bus error
  local lo = i2c_read(0x18, 0x28 + 2 * n)
  local hi = i2c_read(0x18, 0x29 + 2 * n)
  if lo < 0 then return -1000 end
  if hi < 0 then return -1000 end
  local v = hi * 256 + lo
  if v >= 32768 then v = v - 65536 end   -- sign
  return v * 100 // 16384                -- left-justified ±2g -> centi-g
end

function pick(m, a0, a1, a2)
  if m == 1 then return a1 end
  if m == 2 then return a2 end
  return a0
end

function stepv(v, inv)           -- deadzone, gain, clamp; keeps sign
  local d = 0
  if v >= DEAD then d = (v - DEAD) // GAIN end
  if v <= -DEAD then d = -((-v - DEAD) // GAIN) end
  if inv == 1 then d = -d end
  if d > MAXV then d = MAXV end
  if d < -MAXV then d = -MAXV end
  return d
end

while true do
  local clicked = 0
  local g = poll_gesture()
  while g ~= NONE do             -- drain per frame, face.lua-style
    local btn = 0
    if g == TAP then btn = 1 end       -- left
    if g == LONG_TAP then btn = 2 end  -- right
    if btn ~= 0 then
      if not hid(2, btn, 0) then show("no bt") end
      local up = hid(2, 0, 0)
      clicked = 1                -- a click frame sends no motion:
    end                          -- no drag jitter, no cap contention
    g = poll_gesture()
  end
  if clicked == 0 then
    local a0 = axis_cg(0)        -- bank-head touch = the refresh
    local a1 = axis_cg(1)
    local a2 = axis_cg(2)
    if a0 <= -1000 then show("Err")
    elseif a1 <= -1000 then show("Err")
    elseif a2 <= -1000 then show("Err")
    else
      local dx = stepv(pick(MAPX, a0, a1, a2), INVX)
      local dy = stepv(pick(MAPY, a0, a1, a2), INVY)
      if dx * dx + dy * dy ~= 0 then     -- flat = radio silence
        if dx < 0 then dx = dx + 256 end -- two's-complement bytes
        if dy < 0 then dy = dy + 256 end
        local m = hid(3, dx, dy)
      end
      if ble() >= 3 then show("rat") else show("no bt") end
    end
  end
  sleep(33)                      -- ~30 Hz, the display arc's cadence
end
