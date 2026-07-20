"""Produce the patched PAR2860 explorer image: append the blob at the image
end and retarget the stock echo bl at 0xD238 to the blob entry. The ONLY
diffs from stock are those two regions (enforced by verify_patch / tests).

Optional diagnostic marker: replace the display string "STEP" with "TEST" so a
successful OTA is visible on the ring's screen independent of BLE — proves the
image landed regardless of whether the command channel answers."""
import re
import sys
from thumb_bl import encode_bl, decode_bl

IMAGE_BASE = 0x10000000
HOOK_OFF   = 0xD238
HOOK_VADDR = IMAGE_BASE + HOOK_OFF     # 0x1000D238
BLOB_VADDR = 0x1002D7F0
STOCK_HOOK_BYTES = bytes([0x06, 0xF0, 0x5E, 0xFD])   # bl 0x10013cf8 (LE halfwords f006 fd5e)
MARK_FROM = b"STEP"
MARK_TO   = b"TEST"


def marker_offsets(stock: bytes) -> list:
    """Individual byte offsets that a display marker would change (every byte of
    every 'STEP' occurrence). Used by verify_patch to allow them."""
    offs = []
    for m in re.finditer(MARK_FROM, stock):
        offs.extend(range(m.start(), m.start() + len(MARK_FROM)))
    return offs


def build_patched(stock: bytes, blob: bytes, mark: bool = False) -> bytes:
    if IMAGE_BASE + len(stock) != BLOB_VADDR:
        raise ValueError("stock image end (0x%X) != expected blob vaddr (0x%X)"
                         % (IMAGE_BASE + len(stock), BLOB_VADDR))
    if stock[HOOK_OFF:HOOK_OFF + 4] != STOCK_HOOK_BYTES:
        raise ValueError("hook site is not the expected stock echo bl")
    out = bytearray(stock)
    out[HOOK_OFF:HOOK_OFF + 4] = encode_bl(HOOK_VADDR, BLOB_VADDR)
    if mark:
        for m in re.finditer(MARK_FROM, stock):
            out[m.start():m.start() + len(MARK_FROM)] = MARK_TO
    out += blob
    return bytes(out)


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    mark = "--mark" in argv
    if len(args) != 3:
        print("usage: patch_image.py [--mark] <stock.bin> <blob.bin> <out.bin>")
        return 2
    stock = open(args[0], "rb").read()
    blob = open(args[1], "rb").read()
    out = build_patched(stock, blob, mark=mark)
    open(args[2], "wb").write(out)
    tgt = decode_bl(HOOK_VADDR, out[HOOK_OFF:HOOK_OFF + 4])
    note = "; display STEP->TEST (%d occurrences)" % len(list(re.finditer(MARK_FROM, stock))) if mark else ""
    print("patched %d -> %d bytes; hook @0x%X -> 0x%X; blob %d bytes%s"
          % (len(stock), len(out), HOOK_VADDR, tgt, len(blob), note))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
