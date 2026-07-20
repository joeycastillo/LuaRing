import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from thumb_bl import encode_bl, decode_bl

STOCK_PC = 0x1000D238
STOCK_BYTES = bytes([0x06, 0xF0, 0x5E, 0xFD])   # stock: bl 0x10013cf8 (LE halfwords f006 fd5e)
STOCK_TARGET = 0x10013CF8


def test_decode_known_stock_bl():
    assert decode_bl(STOCK_PC, STOCK_BYTES) == STOCK_TARGET


def test_encode_matches_stock_bytes():
    assert encode_bl(STOCK_PC, STOCK_TARGET) == STOCK_BYTES


def test_roundtrip_forward_branch():
    pc, tgt = 0x1000D238, 0x1002D7F0
    b = encode_bl(pc, tgt)
    assert decode_bl(pc, b) == tgt


def test_odd_target_rejected():
    try:
        encode_bl(0x1000D238, 0x1002D7F1)
    except ValueError:
        return
    assert False, "odd target must raise"


if __name__ == "__main__":
    import _run
    _run.run(globals())
