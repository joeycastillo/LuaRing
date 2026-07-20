"""End-to-end CLI data path (no radio): a simulated ring frames its PEEK
replies exactly as the firmware does; the client unframes + reassembles +
windows. Ties par2860_frame + explorer_cli + explorer_dump together."""
import sys, os, asyncio
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
import par2860_frame as pf
from explorer_cli import frame_ping, frame_peek, reassemble
from explorer_dump import dump_range


def _mem(addr, n):
    return bytes((addr + i) & 0xFF for i in range(n))


CAT = b"\x05\x09\x10"   # category prefix the firmware prepends / CLI strips


def _ring_peek_frames(addr, rdlen, cap):
    """The framed notifications the firmware emits for one PEEK window: DATA =
    [05 09 10] + 'PK' addr(4 LE) off(2 LE) n(1) data, each in the envelope."""
    frames, off = [], 0
    while off < rdlen:
        n = min(cap, rdlen - off)
        content = (b"PK" + addr.to_bytes(4, "little") + off.to_bytes(2, "little")
                   + bytes([n]) + _mem(addr + off, n))
        frames.append(pf.frame(CAT + content))
        off += n
    return frames


def _client_peek(cap):
    async def peek(addr, n):
        wire = _ring_peek_frames(addr, n, cap)          # what the ring sends
        # what _on_notify does: unframe, verify+strip the category prefix
        inners = []
        for f in wire:
            data = pf.unframe(f)
            assert data[:3] == CAT
            inners.append(data[3:])
        _, data = reassemble(inners)
        return data
    return peek


def test_request_is_raw():
    # requests are written RAW (the ring's ASCII RX is unframed)
    assert frame_ping() == b"\x99"                       # bare 0x99
    assert frame_peek(0x10000000, 64)[:2] == b"\x88K"    # 0x88 multi-byte prefix


def test_ping_reply_roundtrip():
    # firmware DATA = [05 09 10] + {'P','I',ver}; client strips prefix
    reply = pf.frame(CAT + b"PI\x01")
    data = pf.unframe(reply)
    assert data[:3] == CAT
    content = data[3:]
    assert content[:2] == b"PI" and content[2] == 0x01


def test_full_dump_path_small_frames():
    peek = _client_peek(cap=5)          # mimics max_notify=20 -> 5 data bytes/frame
    data = asyncio.run(dump_range(peek, 0x10000000, 100, window=32))
    assert data == _mem(0x10000000, 100)


def test_full_dump_path_rom_sized():
    peek = _client_peek(cap=229)        # mimics a larger negotiated MTU
    data = asyncio.run(dump_range(peek, 0x0, 0x6000, window=1024))
    assert data == _mem(0x0, 0x6000)


if __name__ == "__main__":
    import _run
    _run.run(globals())
