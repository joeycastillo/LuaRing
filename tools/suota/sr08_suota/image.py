"""OTA image parsing and validation for the SR08 SUOTA CLI.

Header format is tools/make_bin_ota.py's (byte-compatible with ATC1441's
packer, proven by tests/tools/ota_roundtrip_test.py):

  offset  0: signature 70 51        offset 28: uint32 LE timestamp
  offset  2: image id 0xAA          offset 32: encryption byte (0x00)
  offset  3: valid flag 0xFF        offset 33: uint32 LE code size
  offset  4: uint32 LE payload size offset 37: uint32 LE custom info
  offset  8: uint32 LE CRC-32(code) offset 41: 23 bytes 0xFF fill
  offset 12: 16-byte version string

File = 64-byte header + code + 0xFF padding to a 240 multiple, with the
final byte overwritten by the XOR of all preceding bytes (padding is
always >= 1, so the XOR byte never lands on code).

Pure stdlib. Tested by tests/tools/suota_image_test.py with
make_bin_ota.py as the oracle.
"""
import dataclasses
import struct
import zlib

BLOCK = 240
SIGNATURE = b"\x70\x51"
IMAGE_ID = 0xAA
HEADER_LEN = 64


class ImageError(ValueError):
    pass


@dataclasses.dataclass
class OtaImage:
    data: bytes
    payload_size: int
    header_crc32: int
    version: str
    timestamp: int
    code_size: int


def parse(data: bytes) -> OtaImage:
    """Decode the header. No validation beyond minimum length."""
    if len(data) < HEADER_LEN:
        raise ImageError(f"file is {len(data)} bytes - shorter than the 64-byte header")
    payload_size, header_crc32 = struct.unpack_from("<II", data, 4)
    version = data[12:28].split(b"\x00")[0].decode("ascii", "replace")
    timestamp = struct.unpack_from("<I", data, 28)[0]
    code_size = struct.unpack_from("<I", data, 33)[0]
    return OtaImage(data, payload_size, header_crc32, version, timestamp, code_size)


def validate(img: OtaImage) -> list[str]:
    """Return a list of problems; empty means the image is flashable."""
    problems = []
    d = img.data
    if d[0:2] != SIGNATURE:
        problems.append(f"bad signature {d[0:2].hex()} (want {SIGNATURE.hex()})")
    if d[2] != IMAGE_ID:
        problems.append(f"bad image id 0x{d[2]:02x} (want 0x{IMAGE_ID:02x})")
    if len(d) != HEADER_LEN + img.payload_size:
        problems.append(f"file length {len(d)} != 64 + payload size {img.payload_size}")
    if len(d) % BLOCK != 0:
        problems.append(f"file length {len(d)} is not a multiple of the {BLOCK}-byte SUOTA block")
    if img.code_size > img.payload_size:
        problems.append(f"code size {img.code_size} exceeds payload size {img.payload_size}")
    else:
        code = d[HEADER_LEN:HEADER_LEN + img.code_size]
        crc = zlib.crc32(code)
        if crc != img.header_crc32:
            problems.append(f"CRC-32 over code = {crc:08x}, header says {img.header_crc32:08x}")
    xor = 0
    for b in d[:-1]:
        xor ^= b
    if xor != d[-1]:
        problems.append(f"trailing XOR byte {d[-1]:02x} != computed {xor:02x}")
    return problems


def load(path: str, force: bool = False) -> OtaImage:
    """Read, parse, validate. Raises ImageError unless force=True.

    File-access failures also surface as ImageError - the CLI catches that
    one exception type for every image problem.
    """
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        raise ImageError(f"{path}: {e.strerror or e}") from e
    img = parse(data)
    problems = validate(img)
    if problems and not force:
        raise ImageError(f"{path}: " + "; ".join(problems))
    return img
