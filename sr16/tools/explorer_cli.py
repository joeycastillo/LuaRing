"""Host-side framing + reassembly for the PAR2860 explorer commands.
Transport (BLE write/notify) is intentionally a seam: it depends on the
RX-route + MTU verify-items resolved on the bench. Wire format matches
sr16/explorer/explorer_handler.c."""


# PING = a bare 0x99 (proven-routed single-byte command); PEEK = 0x88 'K' + args
# (0x88 is the multi-byte category prefix). Replies still carry inner 'PI'/'PK'.
EXP_PING_CMD = 0x99
EXP_PEEK_CMD = 0x88


def frame_ping() -> bytes:
    return bytes([EXP_PING_CMD])


def frame_peek(addr: int, rdlen: int) -> bytes:
    return (bytes([EXP_PEEK_CMD]) + b"K"
            + (addr & 0xFFFFFFFF).to_bytes(4, "little") + (rdlen & 0xFFFF).to_bytes(2, "little"))


class TargetError(Exception):
    pass


def choose_ring(hits):
    """Pick the single A00A ring from scan hits so `target` can be omitted.
    hits: iterable of (device, name, rssi, is_ring). Returns the chosen hit
    tuple. Raises TargetError (with guidance) on zero or multiple rings."""
    rings = [h for h in hits if h[3]]
    if len(rings) == 1:
        return rings[0]
    if not rings:
        raise TargetError("no A00A ring found in range — run `scan`, or pass an address")
    labels = ", ".join("%s (%s)" % (h[0].address, h[1] or "?") for h in rings)
    raise TargetError("multiple A00A rings found (%s) — pass one explicitly" % labels)


def contiguous_prefix(frames):
    """Like reassemble but tolerant: return (addr, bytes) for the longest run
    contiguous from off 0, ignoring any frames past the first gap. Used by the
    transport to hand a lossy window's partial result to dump_range, which
    retries when it comes back short. addr is None if no data frames seen."""
    chunks = {}
    addr = None
    for f in frames:
        if len(f) < 9 or f[0:2] != b"PK":
            continue
        a = int.from_bytes(f[2:6], "little")
        off = int.from_bytes(f[6:8], "little")
        n = f[8]
        if addr is None:
            addr = a
        elif a != addr:
            continue
        chunks[off] = f[9:9 + n]
    out = bytearray()
    pos = 0
    while pos in chunks:
        out += chunks[pos]
        pos += len(chunks[pos])
    return (addr, bytes(out))


def reassemble(frames):
    """frames: list of PEEK data frames {'P','K',addr(4),off(2),n(1),bytes}.
    Returns (addr, bytes). Raises ValueError on gaps/overlap/inconsistency."""
    chunks = {}
    addr = None
    for f in frames:
        if len(f) < 9 or f[0:2] != b"PK":
            continue                          # ignore echoes / non-data frames
        a = int.from_bytes(f[2:6], "little")
        off = int.from_bytes(f[6:8], "little")
        n = f[8]
        if addr is None:
            addr = a
        elif a != addr:
            raise ValueError("mixed base addresses in reassembly")
        chunks[off] = f[9:9 + n]
    if addr is None:
        return (None, b"")
    out = bytearray()
    pos = 0
    for off in sorted(chunks):
        if off != pos:
            raise ValueError("gap/overlap at off 0x%X (expected 0x%X)" % (off, pos))
        out += chunks[off]
        pos += len(chunks[off])
    return (addr, bytes(out))
