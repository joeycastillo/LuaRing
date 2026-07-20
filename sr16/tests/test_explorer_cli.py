import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from explorer_cli import (frame_ping, frame_peek, reassemble, contiguous_prefix,
                          choose_ring, TargetError)


class _Dev:
    def __init__(self, address):
        self.address = address


def _hit(addr, name, is_ring):
    return (_Dev(addr), name, -50, is_ring)


def _df(addr, off, payload):
    return b"PK" + addr.to_bytes(4, "little") + off.to_bytes(2, "little") + bytes([len(payload)]) + payload


def test_frame_ping():
    assert frame_ping() == b"\x99I"


def test_frame_peek():
    f = frame_peek(0x20000000, 8)
    assert f == b"\x99K" + (0x20000000).to_bytes(4, "little") + (8).to_bytes(2, "little")


def test_reassemble_multiframe():
    frames = [_df(0x1000, 0, b"\xaa\xbb"), _df(0x1000, 2, b"\xcc")]
    addr, data = reassemble(frames)
    assert addr == 0x1000 and data == b"\xaa\xbb\xcc"


def test_reassemble_detects_gap():
    frames = [_df(0x1000, 0, b"\xaa"), _df(0x1000, 2, b"\xcc")]  # missing off=1
    try:
        reassemble(frames)
        assert False
    except ValueError:
        pass


def test_contiguous_prefix_stops_at_gap():
    frames = [_df(0x1000, 0, b"\xaa\xbb"), _df(0x1000, 3, b"\xdd")]  # gap at off=2
    addr, data = contiguous_prefix(frames)
    assert addr == 0x1000 and data == b"\xaa\xbb"


def test_contiguous_prefix_ignores_echo():
    frames = [frame_peek(0x1000, 4), _df(0x1000, 0, b"\x01\x02\x03\x04")]
    addr, data = contiguous_prefix(frames)
    assert addr == 0x1000 and data == b"\x01\x02\x03\x04"


def test_choose_ring_single():
    hits = [_hit("AA:BB", "ring", True), _hit("CC:DD", "phone", False)]
    chosen = choose_ring(hits)
    assert chosen[0].address == "AA:BB"


def test_choose_ring_none():
    try:
        choose_ring([_hit("CC:DD", "phone", False)])
        assert False
    except TargetError as e:
        assert "no A00A ring" in str(e)


def test_choose_ring_multiple():
    hits = [_hit("AA:BB", "r1", True), _hit("EE:FF", "r2", True)]
    try:
        choose_ring(hits)
        assert False
    except TargetError as e:
        assert "multiple" in str(e)


if __name__ == "__main__":
    import _run
    _run.run(globals())
