"""Windowed PEEK orchestration for the PAR2860 explorer — pure logic, no BLE.

The on-ring handler clamps any single PEEK to 4096 bytes (MAX_PEEK), so a ROM
dump cannot be one request. It also runs over a link that has been observed to
be slow/lossy, so we read in modest windows and retry any window that comes
back short or with a gap. `peek` is injected (an async callable
peek(addr, nbytes) -> bytes) so this is testable without bleak: see
test_explorer_dump.py. The real peek lives in explorer_ble.py."""


class DumpError(Exception):
    pass


async def dump_range(peek, base, total, window=1024, max_retries=3, log=None):
    """Read `total` bytes starting at `base` via repeated windowed PEEKs.

    peek(addr, nbytes) -> bytes must return exactly nbytes or raise; a short/
    raising window is retried up to max_retries times before DumpError. Returns
    the concatenated bytes (length == total)."""
    if window <= 0 or window > 4096:
        raise ValueError("window must be 1..4096 (MAX_PEEK)")
    out = bytearray()
    addr = base
    remaining = total
    while remaining > 0:
        n = window if window < remaining else remaining
        data = None
        for attempt in range(max_retries):
            try:
                got = await peek(addr, n)
            except Exception as e:  # noqa: BLE001 — retry any transport/gap error
                if log:
                    log("window @0x%08X len %d attempt %d/%d: %s"
                        % (addr, n, attempt + 1, max_retries, e))
                continue
            if len(got) == n:
                data = got
                break
            if log:
                log("window @0x%08X len %d attempt %d/%d: short (%d)"
                    % (addr, n, attempt + 1, max_retries, len(got)))
        if data is None:
            raise DumpError("window @0x%08X len %d failed after %d retries"
                            % (addr, n, max_retries))
        out += data
        addr += n
        remaining -= n
        if log:
            log("0x%08X  %d/%d bytes" % (addr, len(out), total))
    return bytes(out)
