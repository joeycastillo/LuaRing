#!/usr/bin/env python3
"""lang checker: subset enforcement + scope resolution."""
import os, sys
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import lang  # noqa: E402


def analyze(src):
    return lang.check(lang.parse(src))


def rejected(src, needle, line=None):
    """The pipeline must raise LangError mentioning the subset + needle."""
    try:
        analyze(src)
    except lang.LangError as e:
        msg = str(e)
        assert "not supported in the ring subset" in msg, (src, msg)
        assert needle in msg, (src, needle, msg)
        if line is not None:
            assert e.line == line, (src, e.line)
        return
    raise AssertionError(f"expected rejection: {src!r}")


# --- rejections, each with the subset message + line ---
rejected("local t = {1, 2}", "table")
rejected("x:method()", "method")
rejected("local s = string.sub('a', 1, 1)", "field access")
rejected("local ok = require('mod')", "require", line=1)
rejected("local x = 7 / 2", "division", line=1)
rejected("local x = 1.5", "float", line=1)
rejected("local x = 2e3", "float")

# the counter example: a nested function capturing a containing function's local
rejected(
    "local function counter()\n"
    "  local n = 0\n"
    "  local function tick()\n"
    "    n = n + 1\n"
    "  end\n"
    "  tick()\n"
    "  return n\n"
    "end",
    "captur", line=4)

# --- strictness beyond stock Lua, with plain (non-subset) errors ---
def errors(src, needle):
    try:
        analyze(src)
    except lang.LangError as e:
        assert needle in str(e), (src, needle, str(e))
        return
    raise AssertionError(f"expected LangError: {src!r}")

errors("x = 5", "undeclared")                    # no implicit globals
errors("local x = hour", "call")                 # builtin as a value
errors("show('HI', 'EXTRA')", "argument")        # builtin arity
errors("local x = sleep(10)", "value")           # void builtin in value position
errors("local x = unknown_thing", "unknown")
errors("NONE = 5", "constant")                   # consts are not assignable
errors("local len = 3", "builtin")               # no shadowing builtins
errors("return 1, 2", "multiple")                # single return value only

# --- acceptance: the face's shapes all pass ---
info = analyze(
    "local TIME, DATE = 0, 1\n"
    "local page, on, last = TIME, 1, millis()\n"
    "local function pad2(n)\n"
    "  if n < 10 then return \"0\" .. n end\n"
    "  return \"\" .. n\n"
    "end\n"
    "local function render()\n"
    "  if page == TIME then show(pad2(hour()) .. \" \" .. pad2(minute())) end\n"
    "end\n"
    "power(1)\n"
    "render()\n"
    "while true do\n"
    "  local g = poll_gesture()\n"
    "  if g ~= NONE then\n"
    "    page = (page + 1) % 2\n"
    "    last = millis()\n"
    "  end\n"
    "  sleep(1000)\n"
    "end\n")

# top-level locals are script globals, in declaration order (loop-body ones too)
assert info.globals == {"TIME": 0, "DATE": 1, "page": 2, "on": 3, "last": 4, "g": 5}
# functions record their local slots (params first)
assert set(info.funcs) == {"pad2", "render"}
assert info.funcs["pad2"].slots == {"n": 0}
assert info.funcs["render"].nslots == 0

# a function using only its own params/locals is fine; so is multiple assignment
analyze("local function f(a, b)\n  local c = a + b\n  return c\nend\nlocal x = f(1, 2)")
analyze("local a, b = 1, 2\na, b = b, a")

# predefined consts resolve
analyze("local x = NONE + TAP + LONG_TAP\nlocal e = FOREVER")

# --- i2c builtins (the i2c arc): arity, shadowing, literal ranges ---
errors("local v = i2c_read(0x18)", "takes 2 arguments")
errors("local ok = i2c_write(0x18, 0x20)", "takes 3 arguments")
errors("local p = p30(1)", "takes 0 arguments")
errors("local i2c_read = 1", "shadows a builtin")
errors("local v = i2c_read(0x80, 0)", "out of range")     # addr > 127
errors("local v = i2c_read(0x18, 256)", "out of range")   # reg > 255
errors("local ok = i2c_write(0x18, 0x20, 300)", "out of range")

# accepted: in-range literals and computed args (runtime's job to trap).
analyze("local v = i2c_read(0x18, 0x0F)")
analyze("local ok = i2c_write(0x18, 0x20, 0x57)")
analyze("local d = p30()")
analyze("local a = 24\nlocal v = i2c_read(a, 15)")

# --- hid/ble builtins (the ble arc): arity, literal ranges ---
errors("local x = hid(0, 0)", "argument")           # arity 3
errors("local x = ble(1)", "argument")              # arity 0
errors("local x = hid(4, 0, 0)", "range")           # slot literal 0..3
errors("local x = hid(0, 256, 0)", "range")         # byte literal 0..255
errors("local x = hid(0, 0, -1)", "range")
analyze("local x = hid(1, 0xCD, 0x00)")             # accepted: consumer tap
analyze("local x = hid(2, 1, 0)")                   # accepted: mouse buttons
analyze("local x = hid(3, 0xF6, 10)")               # accepted: mouse motion
analyze("local x = ble()")                          # accepted
errors("local x = ble_event(1)", "argument")        # arity 0
analyze("local x = ble_event()")                    # accepted

print("lang_check_test: subset boundary + scopes green")
