"""Produce the patched PAR2860 explorer image: append the blob at the image
end and retarget the stock echo bl at 0xD238 to the blob entry. The ONLY
diffs from stock are those two regions (enforced by verify_patch / tests)."""
import sys
from thumb_bl import encode_bl, decode_bl

IMAGE_BASE = 0x10000000
HOOK_OFF   = 0xD238
HOOK_VADDR = IMAGE_BASE + HOOK_OFF     # 0x1000D238
BLOB_VADDR = 0x1002D7F0
STOCK_HOOK_BYTES = bytes([0x06, 0xF0, 0x5E, 0xFD])   # bl 0x10013cf8 (LE halfwords f006 fd5e)


def build_patched(stock: bytes, blob: bytes) -> bytes:
    if IMAGE_BASE + len(stock) != BLOB_VADDR:
        raise ValueError("stock image end (0x%X) != expected blob vaddr (0x%X)"
                         % (IMAGE_BASE + len(stock), BLOB_VADDR))
    if stock[HOOK_OFF:HOOK_OFF + 4] != STOCK_HOOK_BYTES:
        raise ValueError("hook site is not the expected stock echo bl")
    out = bytearray(stock)
    out[HOOK_OFF:HOOK_OFF + 4] = encode_bl(HOOK_VADDR, BLOB_VADDR)
    out += blob
    return bytes(out)


def main(argv):
    if len(argv) != 4:
        print("usage: patch_image.py <stock.bin> <blob.bin> <out.bin>")
        return 2
    stock = open(argv[1], "rb").read()
    blob = open(argv[2], "rb").read()
    out = build_patched(stock, blob)
    open(argv[3], "wb").write(out)
    tgt = decode_bl(HOOK_VADDR, out[HOOK_OFF:HOOK_OFF + 4])
    print("patched %d -> %d bytes; hook @0x%X -> 0x%X; blob %d bytes"
          % (len(stock), len(out), HOOK_VADDR, tgt, len(blob)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
