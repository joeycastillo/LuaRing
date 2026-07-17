#!/usr/bin/env python3
"""console.push_frames + push_file translation: the binary bytecode-push
framing (prologue + chunks) and the hw runner's .cmds handling of it."""
import os, struct, sys, zlib
os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import console, lang  # noqa: E402

blob = lang.compile(
    'local banner = "HELLO"\npower(1)\nshow(banner)\nsleep(FOREVER)\n')

frames = console.push_frames(blob, chunk=182)   # macOS MTU 185 - 3

# frame 0: the 12-byte RBCP prologue -- magic, total, crc, little-endian
assert frames[0][:4] == b"RBCP" and len(frames[0]) == 12
total, crc = struct.unpack("<II", frames[0][4:])
assert total == len(blob)
assert crc == zlib.crc32(blob) & 0xFFFFFFFF

# the chunks reassemble to exactly the blob, each within the chunk size
assert all(len(f) <= 182 for f in frames[1:])
assert b"".join(frames[1:]) == blob

# a tiny chunk size still reassembles (worst-case MTU)
tiny = console.push_frames(blob, chunk=20)
assert b"".join(tiny[1:]) == blob and all(len(f) <= 20 for f in tiny[1:])

# the hw runner translates push_file to a local-file binary push
assert console.translate("push_file build/tests/show_hi.rbc") == \
    ("push_blob", "build/tests/show_hi.rbc")

print("push_frames_test: binary framing + push_file translation green")
