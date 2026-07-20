import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from explorer_cli import frame_ping, frame_peek, reassemble


def _df(addr, off, payload):
    return b"PK" + addr.to_bytes(4, "little") + off.to_bytes(2, "little") + bytes([len(payload)]) + payload


def test_frame_ping():
    assert frame_ping() == b"PI"


def test_frame_peek():
    f = frame_peek(0x20000000, 8)
    assert f == b"PK" + (0x20000000).to_bytes(4, "little") + (8).to_bytes(2, "little")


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


if __name__ == "__main__":
    import _run
    _run.run(globals())
