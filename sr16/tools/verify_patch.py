"""Independent structural validator: assert a patched image differs from stock
by EXACTLY the hook retarget + appended blob, and nothing else."""
import sys
from thumb_bl import decode_bl
from patch_image import HOOK_OFF, HOOK_VADDR, BLOB_VADDR

SP_WORD = 0x20007D78


def verify(stock: bytes, patched: bytes, allow_offsets=frozenset()) -> list:
    problems = []
    allow = set(allow_offsets)
    if len(patched) <= len(stock):
        problems.append("patched image is not longer than stock (no appended blob)")
        return problems
    # pre-append region: identical except the 4 hook bytes (and any explicitly
    # allowed offsets, e.g. the STEP->TEST display marker)
    for i in range(len(stock)):
        if patched[i] != stock[i]:
            if HOOK_OFF <= i < HOOK_OFF + 4 or i in allow:
                continue
            problems.append("unexpected diff at 0x%X (stock 0x%02X, patched 0x%02X)"
                            % (i, stock[i], patched[i]))
    # hook must decode to a BL -> blob
    try:
        tgt = decode_bl(HOOK_VADDR, patched[HOOK_OFF:HOOK_OFF + 4])
        if tgt != BLOB_VADDR:
            problems.append("hook does not branch to blob (got 0x%X, want 0x%X)" % (tgt, BLOB_VADDR))
    except ValueError as e:
        problems.append("hook is not a valid BL: %s" % e)
    # vector table sanity (SP word unchanged)
    sp = int.from_bytes(patched[0:4], "little")
    if sp != SP_WORD:
        problems.append("SP word changed (0x%X != 0x%X)" % (sp, SP_WORD))
    return problems


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    mark = "--mark" in argv
    if len(args) != 2:
        print("usage: verify_patch.py [--mark] <stock.bin> <patched.bin>")
        return 2
    stock = open(args[0], "rb").read()
    patched = open(args[1], "rb").read()
    allow = frozenset()
    if mark:
        from patch_image import marker_offsets
        allow = frozenset(marker_offsets(stock))
    problems = verify(stock, patched, allow_offsets=allow)
    if problems:
        for p in problems:
            print("FAIL:", p)
        return 1
    print("OK: diff is exactly hook-retarget + %d appended bytes" % (len(patched) - len(stock)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
