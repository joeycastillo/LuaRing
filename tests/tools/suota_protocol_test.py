#!/usr/bin/env python3
"""protocol.py encodings must match the vendored-SDK ground truth (see module docstring there)."""
import os
import sys

os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))
from sr08_suota import protocol  # noqa: E402

# --- UUIDs (canonical form of the LSB-first arrays in suotar.c:62-73) ---
assert protocol.SERVICE_UUID == "0000fef5-0000-1000-8000-00805f9b34fb"
assert protocol.MEM_DEV_UUID == "8082caa8-41a6-4021-91c6-56f9b954cc34"
assert protocol.GPIO_MAP_UUID == "724249f0-5ec3-4b5f-8804-42345af08651"
assert protocol.PATCH_LEN_UUID == "9d84b9a3-000c-49d8-9183-855b673fda31"
assert protocol.PATCH_DATA_UUID == "457871e8-d516-4ca1-9116-57d0b17b9cb2"
assert protocol.SERV_STATUS_UUID == "5f78df94-798c-46f5-990a-b3eb6a065c88"

# --- command words: uint32 little-endian on the wire, command in the top byte ---
assert protocol.mem_dev_word(0) == b"\x00\x00\x00\x13"   # SPI flash, bank oldest
assert protocol.mem_dev_word(2) == b"\x02\x00\x00\x13"   # SPI flash, bank 2
for bad in (-1, 3):
    try:
        protocol.mem_dev_word(bad)
        assert False, f"bank {bad} should have raised"
    except ValueError:
        pass
assert protocol.gpio_map_word() == b"\x00\x03\x06\x05"    # 0x05060300: MISO P0_5, MOSI P0_6, CS P0_3, SCK P0_0
assert protocol.command_word(protocol.CMD_REBOOT) == b"\x00\x00\x00\xfd"
assert protocol.command_word(protocol.CMD_IMG_END) == b"\x00\x00\x00\xfe"
assert protocol.command_word(protocol.CMD_SERVICE_EXIT) == b"\x00\x00\x00\xff"
assert protocol.patch_len_value(240) == b"\xf0\x00"       # uint16 LE

# --- status decode ---
assert protocol.decode_status(0x02) == "CMP_OK"
assert protocol.decode_status(0x04) == "CRC_ERR"
assert protocol.decode_status(0x10) == "IMG_STARTED"
assert protocol.decode_status(0x42) == "UNKNOWN_0x42"
assert not protocol.is_error(protocol.STATUS_SRV_STARTED)
assert not protocol.is_error(protocol.STATUS_CMP_OK)
assert not protocol.is_error(protocol.STATUS_IMG_STARTED)
assert protocol.is_error(protocol.STATUS_CRC_ERR)
assert protocol.is_error(0x42)  # unknown codes are errors: this is a diagnostic tool, surface loudly

# --- block slicing ---
data = bytes(500)
blocks = list(protocol.iter_blocks(data, 240))
assert blocks[0] == (0, bytes(240))
assert blocks[1] == (240, bytes(240))
assert blocks[2] == (480, bytes(20))  # final short block
exact = list(protocol.iter_blocks(bytes(480), 240))
assert len(exact) == 2 and all(len(b) == 240 for _, b in exact)
try:
    list(protocol.iter_blocks(b"", 240))
    assert False, "empty image should have raised"
except ValueError:
    pass

# --- chunk slicing ---
assert [len(c) for c in protocol.chunks(bytes(240), 100)] == [100, 100, 40]
assert [len(c) for c in protocol.chunks(bytes(240), 240)] == [240]

print("suota_protocol_test: encodings match the vendored-SDK ground truth")
