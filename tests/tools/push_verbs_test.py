#!/usr/bin/env python3
"""console.push_verbs: the CLI's hex-push sequence, proven against the
real device-side parser (proto.c) by piping through the emulator."""
import os, subprocess, sys
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import console, lang  # noqa: E402

EMU = os.path.join("build", "sr08emu")
assert os.path.exists(EMU), "build/sr08emu missing - run via make test"

blob = lang.compile(
    'local banner = "HELLO"\npower(1)\nshow(banner)\nsleep(FOREVER)\n')
lines = console.push_verbs(blob)

# shape: begin / hex... / end, every line within the RX characteristic
assert lines[0] == f"push begin {len(blob)}"
assert lines[-1].startswith("push end ")
for ln in lines:
    assert len(ln.encode()) <= console.RX_MAX, ln
hex_payload = "".join(ln.split()[1] for ln in lines[1:-1])
assert bytes.fromhex(hex_payload) == blob

# end-to-end: the emulator's proto.c accepts the sequence and runs it
drive = "\n".join(lines + ["run", "status"]) + "\n"
r = subprocess.run([EMU], input=drive.encode(), capture_output=True)
out = r.stdout.decode().splitlines()
assert r.returncode == 0, out
assert f"OK push ready {len(blob)}" in out, out
assert "OK run" in out, out
assert any(o.startswith("OK status guest=vm") for o in out), out

print("push_verbs_test: CLI push sequence accepted by the device parser")
