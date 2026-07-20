import sys, os
HERE = os.path.dirname(__file__)
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
from patch_image import build_patched, HOOK_OFF, BLOB_VADDR, HOOK_VADDR
from thumb_bl import decode_bl
from verify_patch import verify

STOCK = open(os.path.join(HERE, "fixtures", "ring_2.5.5.bin"), "rb").read()


def test_blob_lands_at_image_end():
    blob = bytes([0xAA, 0xBB, 0xCC, 0xDD])
    out = build_patched(STOCK, blob)
    assert len(out) == len(STOCK) + len(blob)
    assert out[len(STOCK):] == blob


def test_only_hook_and_append_differ():
    # every pre-append diff must fall inside the 4-byte hook; some hook bytes may
    # coincide with stock (e.g. the BL's high byte is 0xF0 either way), so we
    # assert containment, not that all four changed.
    blob = bytes(range(16))
    out = build_patched(STOCK, blob)
    diffs = [i for i in range(len(STOCK)) if out[i] != STOCK[i]]
    assert diffs, "hook was not patched at all"
    assert all(HOOK_OFF <= i < HOOK_OFF + 4 for i in diffs), diffs


def test_hook_retargeted_to_blob():
    out = build_patched(STOCK, bytes(4))
    assert decode_bl(HOOK_VADDR, out[HOOK_OFF:HOOK_OFF + 4]) == BLOB_VADDR


def test_stock_hook_was_the_echo():
    # guard: we are patching the byte sequence we think we are (LE halfwords f006 fd5e)
    assert STOCK[HOOK_OFF:HOOK_OFF + 4] == bytes([0x06, 0xF0, 0x5E, 0xFD])


def test_verify_accepts_good_patch():
    out = build_patched(STOCK, bytes(range(32)))
    assert verify(STOCK, out) == []


def test_verify_rejects_stray_byte():
    out = bytearray(build_patched(STOCK, bytes(4)))
    out[0x100] ^= 0xFF
    problems = verify(STOCK, bytes(out))
    assert any("unexpected diff" in p for p in problems)


def test_verify_rejects_wrong_target():
    out = bytearray(build_patched(STOCK, bytes(4)))
    out[HOOK_OFF:HOOK_OFF + 4] = bytes([0x06, 0xF0, 0x5E, 0xFD])  # revert to stock target
    problems = verify(STOCK, bytes(out))
    assert any("hook" in p.lower() for p in problems)


if __name__ == "__main__":
    import _run
    _run.run(globals())
