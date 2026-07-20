"""Thumb-2 BL (encoding T1) encode/decode. Verified against stock bytes
06 f0 5e fd @ 0x1000D238 -> bl 0x10013CF8 (see test_thumb_bl.py). Bytes are
little-endian halfwords: objdump shows the halfword values f006 fd5e."""


def encode_bl(pc: int, target: int) -> bytes:
    if (target & 1) or (pc & 1):
        raise ValueError("pc and target must be halfword-aligned (even)")
    off = target - (pc + 4)
    if off < -(1 << 24) or off >= (1 << 24):
        raise ValueError("BL target out of +-16MB range")
    off &= 0x01FFFFFF
    s = (off >> 24) & 1
    i1 = (off >> 23) & 1
    i2 = (off >> 22) & 1
    imm10 = (off >> 12) & 0x3FF
    imm11 = (off >> 1) & 0x7FF
    j1 = ((~i1) & 1) ^ s
    j2 = ((~i2) & 1) ^ s
    hw1 = 0xF000 | (s << 10) | imm10
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | imm11
    return bytes([hw1 & 0xFF, hw1 >> 8, hw2 & 0xFF, hw2 >> 8])


def decode_bl(pc: int, data: bytes) -> int:
    hw1 = data[0] | (data[1] << 8)
    hw2 = data[2] | (data[3] << 8)
    if (hw1 & 0xF800) != 0xF000 or (hw2 & 0xD000) != 0xD000:
        raise ValueError("not a Thumb BL (T1)")
    s = (hw1 >> 10) & 1
    imm10 = hw1 & 0x3FF
    j1 = (hw2 >> 13) & 1
    j2 = (hw2 >> 11) & 1
    imm11 = hw2 & 0x7FF
    i1 = (~(j1 ^ s)) & 1
    i2 = (~(j2 ^ s)) & 1
    off = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
    if s:
        off -= (1 << 25)
    return pc + 4 + off
