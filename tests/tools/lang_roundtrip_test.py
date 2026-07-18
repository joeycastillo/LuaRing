#!/usr/bin/env python3
"""Compiler -> VM round-trip: every compiled blob loads clean in the C VM.
The .rbc format lives in two implementations (rbc.py, rbc.h/vm.c); this
is the test that keeps them the same truth."""
import os, subprocess, sys
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import lang  # noqa: E402

VM_TEST = os.path.join("build", "vm_test")
assert os.path.exists(VM_TEST), "build/vm_test missing - run via make test"

PROGRAMS = [
    "local x = 2 + 3",
    'local s = "HI" .. 5',
    "local x = 0\nwhile x < 10 do x = x + 1 end",
    "local function f(n)\n  if n < 10 then return n + 1 end\n  return n\nend\n"
    "local y = f(4)",
    "local e = FOREVER\nlocal t = TAP",
    # the face's core shapes in one program
    "local page, last = 0, millis()\n"
    "local function pad2(n)\n"
    "  if n < 10 then return \"0\" .. n end\n"
    "  return \"\" .. n\n"
    "end\n"
    "power(1)\n"
    "while true do\n"
    "  local g = poll_gesture()\n"
    "  if g ~= NONE then page = (page + 1) % 4 end\n"
    "  show(pad2(hour()) .. \" \" .. pad2(minute()))\n"
    "  sleep(1000)\n"
    "end\n",
    # the marquee, verbatim shape
    'local banner = "HELLO RING   "\n'
    "local n = len(banner)\n"
    "local off = 0\n"
    "power(1)\n"
    "while true do\n"
    "  show(sub(banner, off, 5))\n"
    "  off = (off + 1) % n\n"
    "  sleep(400)\n"
    "end\n",
    # the i2c arc: the three builtins round-trip the C loader
    "local v = i2c_read(0x18, 0x0F)\n"
    "if v < 0 then show(\"noacc\") end\n"
    "local ok = i2c_write(0x18, 0x20, 0x47)\n"
    "if not ok then show(\"nowr\") end\n"
    "local d = p30()\n",
    # the ble arc: hid emit + the ladder poll round-trip the C loader
    "local ok = hid(0, 0x08, 0x19)\n"
    "if not ok then show(\"no bt\") end\n"
    "if ble() >= 3 then ok = hid(0, 0, 0) end\n",
]

for i, src in enumerate(PROGRAMS):
    blob = lang.compile(src)
    r = subprocess.run([VM_TEST, "--load-check"], input=blob,
                       capture_output=True)
    out = r.stdout.decode().strip()
    assert r.returncode == 0 and out == "OK", \
        f"program {i} rejected by the C loader: {out!r}\n{src}"

print(f"lang_roundtrip_test: {len(PROGRAMS)} compiled blobs load clean in the C VM")
