#!/usr/bin/env python3
"""image.py must parse and validate make_bin_ota.py output (the packer is the oracle)."""
import os
import subprocess
import sys
import tempfile
import zlib

os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import image  # noqa: E402

TIMESTAMP = 1752700000


def pack(code):
    """Run the real packer (the oracle) over a code blob."""
    with tempfile.TemporaryDirectory() as tmp:
        raw = os.path.join(tmp, "code.bin")
        out = os.path.join(tmp, "out.bin")
        with open(raw, "wb") as f:
            f.write(code)
        subprocess.run([sys.executable, "tools/make_bin_ota.py", raw, "-o", out,
                        "--timestamp", str(TIMESTAMP)], check=True, capture_output=True)
        with open(out, "rb") as f:
            return f.read()


def fix_xor(data):
    """Recompute the trailing XOR byte after corrupting something else."""
    x = 0
    for b in data[:-1]:
        x ^= b
    return data[:-1] + bytes([x])


code = bytes(range(256)) * 5  # 1280 bytes of pattern
good = pack(code)

# --- happy path: parse fields match what the packer wrote ---
img = image.parse(good)
assert img.payload_size == len(good) - 64, img.payload_size
assert img.code_size == len(code), img.code_size
assert img.version == "1.900", img.version
assert img.timestamp == TIMESTAMP, img.timestamp
assert img.header_crc32 == zlib.crc32(code), hex(img.header_crc32)
assert image.validate(img) == [], image.validate(img)

# --- load() from a file ---
with tempfile.TemporaryDirectory() as tmp:
    p = os.path.join(tmp, "img.bin")
    with open(p, "wb") as f:
        f.write(good)
    assert image.load(p).data == good

# --- reject: truncated file (length no longer 64 + payload_size, nor a 240 multiple) ---
problems = image.validate(image.parse(good[:-10]))
assert any("length" in p for p in problems), problems

# --- reject: bad signature (XOR fixed up so only the signature is wrong) ---
bad_sig = fix_xor(b"\x00" + good[1:])
problems = image.validate(image.parse(bad_sig))
assert any("signature" in p for p in problems), problems

# --- reject: corrupted trailing XOR byte ---
bad_xor = good[:-1] + bytes([good[-1] ^ 0xFF])
problems = image.validate(image.parse(bad_xor))
assert any("XOR" in p for p in problems), problems

# --- reject: corrupted CRC field (offset 8..12; XOR fixed up) ---
bad_crc = fix_xor(good[:8] + bytes(4) + good[12:])
problems = image.validate(image.parse(bad_crc))
assert any("CRC" in p for p in problems), problems

# --- load() raises ImageError with problems joined; force=True lets it through ---
with tempfile.TemporaryDirectory() as tmp:
    p = os.path.join(tmp, "bad.bin")
    with open(p, "wb") as f:
        f.write(bad_sig)
    try:
        image.load(p)
        assert False, "load() should have raised"
    except image.ImageError as e:
        assert "signature" in str(e), e
    assert image.load(p, force=True).data == bad_sig

# --- shorter than a header ---
try:
    image.parse(b"\x70\x51\xAA")
    assert False, "parse() should have raised"
except image.ImageError:
    pass

# --- missing file surfaces as ImageError, not FileNotFoundError (cli catches ImageError) ---
try:
    image.load("/nonexistent/no-such-image.bin")
    assert False, "load() should have raised"
except image.ImageError as e:
    assert "no-such-image.bin" in str(e), e

print("suota_image_test: parse/validate/load agree with the packer oracle")
