#!/usr/bin/env python3
"""Re-capture assert_display expectations from the emulator.

Replays each .cmds file verb-by-verb against ./build/sr08emu; at every
assert_display, queries `display`, rewrites the expectation to the actual
bytes, then sends the rewritten assert (state stays identical). Any other
ERR reply aborts — this tool refreshes bytes, it must never paper over a
behavioral failure. Usage: python3 tools/recapture_display.py tests/*.cmds
"""
import re
import subprocess
import sys


def recapture(path):
    proc = subprocess.Popen(["./build/sr08emu"], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, text=True, bufsize=1)

    def send(verb):
        proc.stdin.write(verb + "\n")
        proc.stdin.flush()
        return proc.stdout.readline().strip()

    out, changed = [], False
    for raw in open(path):
        line = raw.rstrip("\n")
        s = line.strip()
        if not s or s.startswith("#"):
            out.append(line)
            continue
        if s.startswith("assert_display"):
            m = re.match(r"OK display (\S+) (\S+) (\S+) (\S+) (\S+)",
                         send("display"))
            assert m, (path, "display did not answer")
            new = f"assert_display {''.join(m.groups())}"
            changed |= (new != s)
            reply = send(new)
            assert reply.startswith("OK"), (path, new, reply)
            out.append(new)
            continue
        reply = send(s)
        assert not reply.startswith("ERR"), (path, s, reply)
        out.append(line)
    proc.stdin.close()
    proc.wait()
    with open(path, "w") as f:
        f.write("\n".join(out) + "\n")
    return changed


if __name__ == "__main__":
    for p in sys.argv[1:]:
        print(("rewrote " if recapture(p) else "  clean ") + p)
