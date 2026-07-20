"""BLE transport rind for the PAR2860 explorer. All bleak usage lives here.

Mirrors the SR08 suota transport pattern: a thin, bench-tested-only layer over
bleak. The pure logic (framing, reassembly, windowed dump) lives in
explorer_cli.py / explorer_dump.py and is unit-tested without a radio.

The control channel is the vendor A00A service's writable command
characteristic (RE 2026-07-20, design doc section 6.4): a GATT write to it
invokes the on-ring handler FUN_1000D21C; replies arrive as notifications on
the same service's notifiable characteristic. We do not hardcode the 16-bit
handles — they are runtime-assigned — so we enumerate A00A and pick the write
and notify characteristics by their properties.
"""
import asyncio

from bleak import BleakClient, BleakScanner

from explorer_cli import frame_ping, frame_peek, contiguous_prefix, reassemble
from par2860_frame import frame, unframe, FrameError

A00A_SERVICE = "0000a00a-0000-1000-8000-00805f9b34fb"
# Confirmed command channel (bench 2026-07-20): the undocumented ASCII handler
# (FUN_1000D21C) takes RAW writes on B002 and replies 0xAB-FRAMED on B003.
CMD_WRITE_UUID  = "0000b002-0000-1000-8000-00805f9b34fb"
CMD_NOTIFY_UUID = "0000b003-0000-1000-8000-00805f9b34fb"
DEFAULT_REPLY_TIMEOUT = 30.0   # the ring advertises sparsely and the link is slow


class ExplorerError(Exception):
    pass


async def scan(timeout=8.0, all_devices=False):
    """Advertise-scan; default filters to advertisers exposing service A00A."""
    found = await BleakScanner.discover(timeout=timeout, return_adv=True)
    hits = []
    for device, adv in found.values():
        uuids = [u.lower() for u in (adv.service_uuids or [])]
        is_ring = A00A_SERVICE in uuids or "a00a" in " ".join(uuids)
        if all_devices or is_ring:
            hits.append((device, adv.local_name or device.name or "", adv.rssi, is_ring))
    hits.sort(key=lambda h: (h[3], h[2]), reverse=True)
    return hits


class ExplorerLink:
    """A connected explorer session: ping() and peek() over the A00A channel."""

    def __init__(self, client, write_uuid, notify_uuid,
                 write_response=False, reply_timeout=DEFAULT_REPLY_TIMEOUT, log=None):
        self._client = client
        self._write_uuid = write_uuid
        self._notify_uuid = notify_uuid
        self._write_response = write_response
        self.reply_timeout = reply_timeout
        self._log = log or (lambda *_: None)
        self._frames = []

    def _on_notify(self, _handle, data):
        # Replies are transport-framed, and their DATA begins with the category
        # prefix 05 02 10 (activity carrier the device prepends) — strip it to recover
        # our real content, then let the reassembly logic work on it. Drop
        # malformed frames and any real notification that isn't ours.
        try:
            payload = unframe(bytes(data))
        except FrameError:
            return
        if payload[:3] == b"\x05\x02\x10":
            self._frames.append(payload[3:])

    async def __aenter__(self):
        await self._client.start_notify(self._notify_uuid, self._on_notify)
        return self

    async def __aexit__(self, *exc):
        try:
            await self._client.stop_notify(self._notify_uuid)
        except Exception:  # noqa: BLE001 — teardown best-effort
            pass

    async def _write(self, inner):
        # RX side of the ASCII channel is RAW (bench-confirmed): FUN_1000D21C
        # dispatches on the raw first byte, no envelope. (Replies come back
        # 0xAB-framed and are unwrapped in _on_notify.)
        await self._client.write_gatt_char(self._write_uuid, inner,
                                            response=self._write_response)

    async def ping(self, timeout=None):
        timeout = timeout or self.reply_timeout
        self._frames.clear()
        await self._write(frame_ping())
        loop = asyncio.get_event_loop()
        deadline = loop.time() + timeout
        while loop.time() < deadline:
            for f in self._frames:
                if len(f) >= 3 and f[0:2] == b"PI":
                    return {"version": f[2]}
            await asyncio.sleep(0.02)
        raise ExplorerError("no PING reply within %.1fs" % timeout)

    async def peek(self, addr, nbytes, timeout=None):
        """One windowed PEEK. Returns the contiguous-from-0 bytes received
        (may be < nbytes on a lossy window; dump_range retries)."""
        timeout = timeout or self.reply_timeout
        self._frames.clear()
        await self._write(frame_peek(addr, nbytes))
        loop = asyncio.get_event_loop()
        deadline = loop.time() + timeout
        while loop.time() < deadline:
            _, data = contiguous_prefix(self._frames)
            if len(data) >= nbytes:
                try:
                    _, full = reassemble(self._frames)
                    return full[:nbytes]
                except ValueError:
                    return data[:nbytes]
            await asyncio.sleep(0.02)
        _, data = contiguous_prefix(self._frames)
        return data[:nbytes]


CCCD_UUID = "00002902-0000-1000-8000-00805f9b34fb"


def describe_services(client):
    """Return a human-readable dump of every service/characteristic/descriptor,
    with properties — the diagnostic for picking the right A00A chars."""
    lines = []
    for svc in client.services:
        lines.append("service %s  %s" % (svc.uuid, svc.description or ""))
        for ch in svc.characteristics:
            has_cccd = any(d.uuid.lower() == CCCD_UUID for d in ch.descriptors)
            lines.append("  char %s  props=[%s]%s  %s"
                         % (ch.uuid, ",".join(ch.properties),
                            " +CCCD" if has_cccd else "", ch.description or ""))
    return "\n".join(lines)


def _has_cccd(ch):
    return any(d.uuid.lower() == CCCD_UUID for d in ch.descriptors)


async def probe_channels(client, write_uuid, payload, response=False, timeout=8.0, raw=False, log=None):
    """Diagnostic: subscribe to EVERY notify+CCCD characteristic, write `payload`
    to `write_uuid`, and return a list of (source_char_uuid, data) for whatever
    arrives. Resolves 'which characteristic do replies come back on' when the
    reply channel differs from the write channel."""
    notif_chars = [ch for svc in client.services for ch in svc.characteristics
                   if ({"notify", "indicate"} & set(ch.properties)) and _has_cccd(ch)]
    received = []

    def make_cb(uuid):
        def cb(_h, data):
            received.append((uuid, bytes(data)))
        return cb

    for ch in notif_chars:
        await client.start_notify(ch.uuid, make_cb(ch.uuid))
    if log:
        log("subscribed: %s" % ", ".join(c.uuid[4:8] for c in notif_chars))
    reads = []
    try:
        wire = payload if raw else frame(payload)
        await client.write_gatt_char(write_uuid, wire, response=response)
        if log:
            log("wrote %s (%s %s) to %s (response=%s); waiting %.1fs..."
                % (payload.hex(), "raw" if raw else "framed", wire.hex(),
                   write_uuid[4:8], response, timeout))
        await asyncio.sleep(timeout)
        # write-then-read response pattern: read back the write char + all
        # readable notify chars (the reply may be a value read, not a push —
        # e.g. a notify char with no CCCD that macOS cannot subscribe to).
        readable = {write_uuid} | {c.uuid for c in notif_chars}
        for uuid in readable:
            ch = client.services.get_characteristic(uuid)
            if ch is not None and "read" in ch.properties:
                try:
                    reads.append((uuid, bytes(await client.read_gatt_char(uuid))))
                except Exception as e:  # noqa: BLE001
                    if log:
                        log("read %s failed: %s" % (uuid[4:8], e))
    finally:
        for ch in notif_chars:
            try:
                await client.stop_notify(ch.uuid)
            except Exception:  # noqa: BLE001
                pass
    return {"notifications": received, "reads": reads}


async def map_channels(client, payload=b"PI", response=False, per_write_wait=8.0, raw=False, log=None):
    """Sweep every writable characteristic: write `payload` (framed) to it, then
    watch all CCCD-notify chars and read back all readable chars. Returns a list
    of (write_uuid, events) where events is [(source, data, is_notify)]. The
    caller flags any event whose unframed inner payload matches our handler's
    signature — that identifies the command char AND the reply char at once."""
    chars = [ch for svc in client.services for ch in svc.characteristics]
    writ = [c for c in chars if {"write", "write-without-response"} & set(c.properties)]
    notif = [c for c in chars if ({"notify", "indicate"} & set(c.properties)) and _has_cccd(c)]
    readable = [c for c in chars if "read" in c.properties]
    inbox = []

    def make_cb(u):
        def cb(_h, d):
            inbox.append((u, bytes(d)))
        return cb

    for c in notif:
        await client.start_notify(c.uuid, make_cb(c.uuid))
    results = []
    disconnected_by = None
    try:
        wire = payload if raw else frame(payload)
        for wc in writ:
            inbox.clear()
            try:
                await client.write_gatt_char(wc.uuid, wire, response=response)
            except Exception as e:  # noqa: BLE001
                results.append((wc.uuid, [("<write failed: %s>" % e, b"", False)]))
                # a write that fails because the device just rebooted is itself a signal
                if not client.is_connected:
                    disconnected_by = wc.uuid
                    break
                continue
            if log:
                log("wrote to %s; waiting %.1fs..." % (wc.uuid[4:8], per_write_wait))
            await asyncio.sleep(per_write_wait)
            # reboot signal: the ring dropped the link after this write
            if not client.is_connected:
                disconnected_by = wc.uuid
                results.append((wc.uuid, [("<LINK DROPPED — device rebooted>", b"", False)]))
                break
            events = [(u + "(notify)", d, True) for (u, d) in inbox]
            for rc in readable:
                try:
                    v = bytes(await client.read_gatt_char(rc.uuid))
                    if any(v):
                        events.append((rc.uuid + "(read)", v, False))
                except Exception:  # noqa: BLE001
                    pass
            results.append((wc.uuid, events))
    finally:
        if client.is_connected:
            for c in notif:
                try:
                    await client.stop_notify(c.uuid)
                except Exception:  # noqa: BLE001
                    pass
    return {"results": results, "disconnected_by": disconnected_by}


def _pick_chars(client, write_uuid=None, notify_uuid=None):
    """Return (write_uuid, notify_uuid) for the command channel.

    Bench-confirmed (2026-07-20): the undocumented ASCII handler FUN_1000D21C
    takes RAW writes on B002 and replies 0xAB-framed on B003 (both in service
    A00A). Default to those; explicit overrides win; fall back to a generic
    scan only if the ring doesn't expose them."""
    chars = [ch for svc in client.services for ch in svc.characteristics]
    by_uuid = {ch.uuid.lower(): ch for ch in chars}
    writable = {"write", "write-without-response"}
    subscribable = {"notify", "indicate"}

    if write_uuid is None and CMD_WRITE_UUID in by_uuid:
        write_uuid = CMD_WRITE_UUID
    if notify_uuid is None and CMD_NOTIFY_UUID in by_uuid:
        notify_uuid = CMD_NOTIFY_UUID

    if write_uuid is None:
        for ch in chars:
            if writable & set(ch.properties):
                write_uuid = ch.uuid
                break
    if notify_uuid is None:
        for ch in chars:
            if (subscribable & set(ch.properties)) and _has_cccd(ch):
                notify_uuid = ch.uuid
                break
    if not write_uuid or not notify_uuid:
        raise ExplorerError(
            "could not resolve the command channel (write=%s notify=%s). "
            "Run `services` to see the layout, then pass --write-uuid/--notify-uuid."
            % (write_uuid, notify_uuid))
    return write_uuid, notify_uuid


async def connect(address, write_response=False, reply_timeout=DEFAULT_REPLY_TIMEOUT,
                  write_uuid=None, notify_uuid=None, log=None):
    """Connect and build an ExplorerLink (not yet entered — use `async with`)."""
    client = BleakClient(address)
    await client.connect()
    write_uuid, notify_uuid = _pick_chars(client, write_uuid, notify_uuid)
    if log:
        log("A00A write=%s notify=%s" % (write_uuid, notify_uuid))
    return client, ExplorerLink(client, write_uuid, notify_uuid,
                                write_response=write_response,
                                reply_timeout=reply_timeout, log=log)
