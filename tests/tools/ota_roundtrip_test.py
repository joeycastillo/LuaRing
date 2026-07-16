#!/usr/bin/env python3
"""make_bin_ota.py must round-trip ATC's output.bin byte-identically.

Strips the 64-byte header and padding from ATC's known-good OTA image,
repacks the raw code with the original header timestamp, and requires
bit-exact equality. Verified feasible on 2026-07-16: the only
non-deterministic header field is the timestamp.
"""
import os
import struct
import subprocess
import sys
import tempfile

os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
ORACLE = ("Firmware_src/projects/target_apps/ble_examples/"
          "prox_reporter/Eclipse/output.bin")

with open(ORACLE, "rb") as f:
    oracle = f.read()

code_size = struct.unpack_from("<I", oracle, 33)[0]
timestamp = struct.unpack_from("<I", oracle, 28)[0]
code = oracle[64:64 + code_size]

with tempfile.TemporaryDirectory() as tmp:
    raw = os.path.join(tmp, "code.bin")
    out = os.path.join(tmp, "out.bin")
    with open(raw, "wb") as f:
        f.write(code)
    subprocess.run([sys.executable, "tools/make_bin_ota.py", raw, "-o", out,
                    "--timestamp", str(timestamp)],
                   check=True, capture_output=True)
    with open(out, "rb") as f:
        repacked = f.read()

assert len(repacked) % 240 == 0, "image is not a whole number of SUOTA blocks"
assert len(repacked) == len(oracle), f"length {len(repacked)} != {len(oracle)}"
assert repacked == oracle, "repacked image differs from ATC's output.bin"
print("ota_roundtrip_test: repack of ATC's output.bin is byte-identical")
