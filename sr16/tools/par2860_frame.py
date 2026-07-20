"""PAR2860 BLE transport frame: [0xAB][0x01][len:u16 BE][crc16:u16 BE][payload].

The command channel wraps every write and every reply in this envelope; the
inner payload is what the on-ring handler (FUN_1000D21C) dispatches on. The
checksum is CRC-16/ARC (poly 0xA001 reflected, init 0x0000) — identified from
the firmware's table (table[1]=0xC0C1) and verified against a real stock frame
(ab 01 00 03 3d 11 05 03 10 -> crc(05 03 10)=0x3d11). See par2860_api.h /
GHIDRA_NOTES: the firmware computes this via FUN_1001484C."""

FRAME_MAGIC = 0xAB
FRAME_FLAGS = 0x01
FRAME_HDR = 6


class FrameError(Exception):
    pass


def crc16_arc(data) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if (crc & 1) else (crc >> 1)
    return crc & 0xFFFF


def frame(payload: bytes) -> bytes:
    """Wrap an inner payload in the transport envelope."""
    n = len(payload)
    crc = crc16_arc(payload)
    return bytes([FRAME_MAGIC, FRAME_FLAGS, (n >> 8) & 0xFF, n & 0xFF,
                  (crc >> 8) & 0xFF, crc & 0xFF]) + bytes(payload)


def unframe(buf: bytes) -> bytes:
    """Validate an envelope and return its inner payload. Raises FrameError."""
    if len(buf) < FRAME_HDR:
        raise FrameError("short frame (%d bytes)" % len(buf))
    if buf[0] != FRAME_MAGIC:
        raise FrameError("bad magic 0x%02x" % buf[0])
    n = (buf[2] << 8) | buf[3]
    if len(buf) < FRAME_HDR + n:
        raise FrameError("truncated: need %d payload bytes, have %d" % (n, len(buf) - FRAME_HDR))
    payload = buf[FRAME_HDR:FRAME_HDR + n]
    want = (buf[4] << 8) | buf[5]
    got = crc16_arc(payload)
    if got != want:
        raise FrameError("crc mismatch: frame=0x%04x computed=0x%04x" % (want, got))
    return payload
