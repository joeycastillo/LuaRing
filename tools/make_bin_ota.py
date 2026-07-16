#!/usr/bin/env python3
"""SUOTA image packer for the SR08 ring (DA14585).

Wraps a raw firmware binary in the 64-byte OTA header the SR08's SUOTA
bootloader expects, pads the payload with 0xFF to make header+payload a
multiple of the 240-byte SUOTA block size, and overwrites the final byte
with the XOR of all preceding bytes. Byte-compatible with ATC1441's
Eclipse/make_bin_ota.py (proven by tests/tools/ota_roundtrip_test.py),
minus its hardcoded Windows output path.

usage: make_bin_ota.py prox_reporter.bin -o output.bin [--timestamp N]
"""
import argparse
import struct
import time

BLOCK = 240
SIGNATURE = b"\x70\x51"
IMAGE_ID = 0xAA
VALID_FLAG = 0xFF
VERSION = "1.900"
CUSTOM_INFO = 0x00170001


def crc32(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xEDB88320 if crc & 1 else crc >> 1
    return crc ^ 0xFFFFFFFF


def pack(code, timestamp):
    padding = (BLOCK - ((len(code) + 64) % BLOCK)) % BLOCK
    if padding == 0:
        padding = BLOCK  # never let the XOR byte clobber the last code byte
    payload = code + b"\xFF" * padding
    version = VERSION.encode("ascii") + b"\x00" + b"\xFF" * (16 - len(VERSION) - 1)
    header = (SIGNATURE
              + struct.pack("<BB", IMAGE_ID, VALID_FLAG)
              + struct.pack("<II", len(payload), crc32(code))
              + version
              + struct.pack("<IB", timestamp, 0x00)  # timestamp; encryption off
              + struct.pack("<II", len(code), CUSTOM_INFO)
              + b"\xFF" * 23)
    assert len(header) == 64
    image = header + payload
    xor = 0
    for byte in image[:-1]:
        xor ^= byte
    return image[:-1] + bytes([xor])


def main():
    ap = argparse.ArgumentParser(
        description="SUOTA image packer for the SR08 ring")
    ap.add_argument("input", help="raw firmware binary (objcopy -O binary)")
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--timestamp", type=int, default=None,
                    help="fixed header timestamp (for reproducible tests)")
    args = ap.parse_args()

    with open(args.input, "rb") as f:
        code = f.read()
    ts = args.timestamp if args.timestamp is not None else int(time.time())
    image = pack(code, ts)
    with open(args.output, "wb") as f:
        f.write(image)
    print(f"{args.output}: {len(image)} bytes "
          f"({len(code)} code + 64 header + {len(image) - len(code) - 64} pad), "
          f"{len(image) // BLOCK} SUOTA blocks of {BLOCK}")


if __name__ == "__main__":
    main()
