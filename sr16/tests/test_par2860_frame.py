import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from par2860_frame import crc16_arc, frame, unframe, FrameError

# Ground truth: a real reply frame the stock firmware sends.
STOCK_FRAME = bytes.fromhex("ab0100033d11050310")
STOCK_PAYLOAD = bytes.fromhex("050310")
STOCK_CRC = 0x3D11

# The firmware's CRC table, extracted from the image (avoids trusting a
# hand-written table — see the CLAUDE.md CRC-hallucination warning).
_IMG = os.path.join(os.path.dirname(__file__), "fixtures", "ring_2.5.5.bin")
_TBL_OFF = 0x2C2D0   # file offset of the CRC-16 table (ptr 0x1002C2D0 in FUN_1001484C)


def _table_crc(data):
    d = open(_IMG, "rb").read()
    table = [d[_TBL_OFF + 2 * i] | (d[_TBL_OFF + 2 * i + 1] << 8) for i in range(256)]
    crc = 0
    for b in data:
        crc = table[(crc ^ b) & 0xFF] ^ (crc >> 8)
    return crc & 0xFFFF


def test_crc_matches_stock_frame():
    assert crc16_arc(STOCK_PAYLOAD) == STOCK_CRC


def test_crc_matches_firmware_table():
    # our bitwise CRC must equal the firmware's own table-driven CRC
    for payload in (b"", b"\x05\x03\x10", b"PI", b"PK\x00\x00\x00\x10\x00\x00",
                    bytes(range(40))):
        assert crc16_arc(payload) == _table_crc(payload), payload.hex()


def test_frame_matches_stock_bytes():
    assert frame(STOCK_PAYLOAD) == STOCK_FRAME


def test_roundtrip():
    for payload in (b"PI", b"PK\x00\x00\x00\x10\x00\x20", bytes(range(60))):
        assert unframe(frame(payload)) == payload


def test_unframe_rejects_bad_magic():
    bad = bytearray(frame(b"PI")); bad[0] = 0x00
    try:
        unframe(bytes(bad)); assert False
    except FrameError:
        pass


def test_unframe_rejects_bad_crc():
    bad = bytearray(frame(b"PI")); bad[-1] ^= 0xFF
    try:
        unframe(bytes(bad)); assert False
    except FrameError:
        pass


if __name__ == "__main__":
    import _run
    _run.run(globals())
