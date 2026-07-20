import sys, os, asyncio
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from explorer_dump import dump_range, DumpError

# fake memory: byte value = addr & 0xFF
def _mem(addr, n):
    return bytes((addr + i) & 0xFF for i in range(n))


def _make_peek(fail_plan=None):
    """fail_plan: dict {window_index: n_fails_before_success}. Counts calls."""
    fail_plan = dict(fail_plan or {})
    calls = {"count": 0, "by_addr": {}}

    async def peek(addr, n):
        calls["count"] += 1
        idx = calls["by_addr"].get(addr, 0)
        calls["by_addr"][addr] = idx + 1
        need = fail_plan.get(addr, 0)
        if idx < need:
            # simulate a short/gap window: return fewer bytes
            return _mem(addr, max(0, n - 1))
        return _mem(addr, n)

    return peek, calls


def test_dump_exact_multiple():
    peek, _ = _make_peek()
    data = asyncio.run(dump_range(peek, 0x20000000, 2048, window=1024))
    assert data == _mem(0x20000000, 2048)


def test_dump_ragged_last_window():
    peek, calls = _make_peek()
    data = asyncio.run(dump_range(peek, 0x0, 100, window=64))
    assert data == _mem(0x0, 100)
    assert calls["count"] == 2  # 64 + 36


def test_dump_retries_short_window():
    # the window at 0x40 returns short twice, then succeeds
    peek, calls = _make_peek(fail_plan={0x40: 2})
    data = asyncio.run(dump_range(peek, 0x0, 128, window=64, max_retries=3))
    assert data == _mem(0x0, 128)
    assert calls["by_addr"][0x40] == 3  # 2 short + 1 good


def test_dump_gives_up_after_retries():
    peek, _ = _make_peek(fail_plan={0x0: 99})
    try:
        asyncio.run(dump_range(peek, 0x0, 64, window=64, max_retries=3))
        assert False
    except DumpError:
        pass


def test_window_bounds_checked():
    peek, _ = _make_peek()
    try:
        asyncio.run(dump_range(peek, 0x0, 64, window=8192))
        assert False
    except ValueError:
        pass


if __name__ == "__main__":
    import _run
    _run.run(globals())
