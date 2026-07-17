#!/usr/bin/env python3
"""console.py pure helpers: notify reassembly + .cmds translation."""
import os, sys
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import console  # noqa: E402

# --- reassembly: chunks accumulate until newline; one reply per line ---
r = console.Reassembler()
assert r.feed(b"OK dis") == []
assert r.feed(b"play 77 77\n") == ["OK display 77 77"]
assert r.feed(b"OK a\nOK b\n") == ["OK a", "OK b"]
assert r.feed(b"tail no newline") == []
assert r.feed(b"\n") == ["tail no newline"]
assert r.feed(b"") == []

# --- .cmds translation: wait -> sleep, touch -> down/sleep/up, sim-only rejected ---
assert console.translate("wait 400") == ("sleep", 400)
assert console.translate("touch") == ("touch", 80)
assert console.translate("touch 700") == ("touch", 700)
assert console.translate("set_battery_mv 3800") == ("reject", "sim-only verb")
assert console.translate("# comment") == ("skip", None)
assert console.translate("") == ("skip", None)
assert console.translate("   ") == ("skip", None)
assert console.translate("assert_display 7777007777") == ("verb", "assert_display 7777007777")
assert console.translate("text JOEY") == ("verb", "text JOEY")

# --- verb lines are capped at the RX characteristic's 120 bytes ---
long_line = "text " + "A" * 130
kind, detail = console.translate(long_line)
assert kind == "reject" and "120" in detail

print("suota_console_test: reassembly and .cmds translation behave")
