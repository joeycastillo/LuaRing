-- test fixture: recursion past VM_FRAMES_MAX
local function f(n)
  return f(n + 1)
end
local x = f(0)
