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

A00A_SERVICE = "0000a00a-0000-1000-8000-00805f9b34fb"
DEFAULT_REPLY_TIMEOUT = 6.0   # generous: the link has been observed slow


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
        self._frames.append(bytes(data))

    async def __aenter__(self):
        await self._client.start_notify(self._notify_uuid, self._on_notify)
        return self

    async def __aexit__(self, *exc):
        try:
            await self._client.stop_notify(self._notify_uuid)
        except Exception:  # noqa: BLE001 — teardown best-effort
            pass

    async def _write(self, payload):
        await self._client.write_gatt_char(self._write_uuid, payload,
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


def _pick_chars(client, write_uuid=None, notify_uuid=None):
    """Return (write_uuid, notify_uuid) for the A00A command channel.

    A notify characteristic is only usable if it actually carries a CCCD
    descriptor (its absence is exactly the CBATT Code 10 we hit), so require
    one. Explicit overrides win. write and notify may be the same characteristic
    only if that char both is writable and has a CCCD."""
    svc = client.services.get_service(A00A_SERVICE)
    if svc is None:
        raise ExplorerError("service A00A not found on device")
    if write_uuid is None:
        for ch in svc.characteristics:
            if {"write", "write-without-response"} & set(ch.properties):
                write_uuid = ch.uuid
                break
    if notify_uuid is None:
        for ch in svc.characteristics:
            if ({"notify", "indicate"} & set(ch.properties)
                    and any(d.uuid.lower() == CCCD_UUID for d in ch.descriptors)):
                notify_uuid = ch.uuid
                break
    if not write_uuid or not notify_uuid:
        raise ExplorerError(
            "could not resolve A00A command channel (write=%s notify=%s). "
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
