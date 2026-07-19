"""The SR08 console transport: device verbs over the custs1 GATT service.

Ground truth for the UUIDs and framing is src/target/config/user_custs1_def.c
(3b spec section 5): one verb line written to CONSOLE_RX (<=120 bytes), one
newline-terminated reply notified back on CONSOLE_TX in <=20-byte chunks.

MTU note: the ring's write handler asserts on long writes (offset != 0,
custs1_task.c). macOS/CoreBluetooth negotiates MTU >= 185 automatically, so
a <=120-byte write always rides a single ATT request; verb() still checks
the negotiated size and refuses rather than risk the assert.
"""

from __future__ import annotations

import asyncio

# bleak (and transport, which imports it) load lazily inside Console so the
# pure helpers (Reassembler, translate) stay importable under the bare
# system python3 that runs tests/tools/.


class ConsoleError(Exception):
    pass

SERVICE_UUID = "56a22a82-a48c-438f-8f96-b69a6ce14bf2"
RX_UUID = "a2fa06ee-96ce-492d-af74-4537467d0d28"   # verb in: write / write-no-rsp
TX_UUID = "15bb0214-bc15-48d4-b10c-29d719ae449e"   # reply out: notify
BC_UUID = "9072e8fd-2c2c-4da9-a6e6-ec3192afe3e2"   # bytecode in: binary stream (Phase 5)

RX_MAX = 120        # the RX characteristic's max_length (user_custs1_def.h)
TOUCH_TAP_MS = 80   # a plain "touch" in .cmds: press this long

STALE_BOND_HINT = (
    "{who} dropped the link almost immediately: the classic stale-bond "
    "signature (the ring rebooted and lost its RAM bond; this host kept "
    "the old key) — or the ring is gated and unbonded. Fix: System "
    "Settings > Bluetooth > Forget the ring, then re-pair via the ring's "
    "PAIr? carousel — or use SAFE? on the ring for the unencrypted "
    "surface. ({err})"
)

# Verbs the emulator harness implements outside the shared protocol layer --
# they drive the SIMULATION, not the device, and cannot run on hardware.
SIM_ONLY_VERBS = {"set_battery_mv"}


def push_frames(blob: bytes, chunk: int) -> list[bytes]:
    """The binary bytecode-push frame sequence (Phase 5, P5-4 final form).
    Device side: user_proxr.c's BYTECODE_RX stream handler. Frame 0 is the
    12-byte prologue "RBCP" + total u32 + crc u32 (LE); the rest is the
    raw blob in `chunk`-byte writes. The ring notifies the verdict
    ("OK push ready N" / "ERR push ...") on CONSOLE_TX when the declared
    total arrives."""
    import struct
    import zlib

    frames = [b"RBCP" + struct.pack("<II", len(blob), zlib.crc32(blob) & 0xFFFFFFFF)]
    for i in range(0, len(blob), chunk):
        frames.append(blob[i:i + chunk])
    return frames


class Reassembler:
    """Accumulate notify chunks; emit complete newline-terminated lines."""

    def __init__(self) -> None:
        self._buf = bytearray()

    def feed(self, chunk: bytes) -> list[str]:
        self._buf.extend(chunk)
        lines: list[str] = []
        while True:
            nl = self._buf.find(b"\n")
            if nl < 0:
                return lines
            lines.append(self._buf[:nl].decode("utf-8", errors="replace"))
            del self._buf[: nl + 1]


def translate(line: str) -> tuple[str, object]:
    """One .cmds line -> what the hardware runner should do with it.

    ("skip", None)      comment or blank
    ("sleep", ms)       wait verb: real elapsed time on real hardware
    ("touch", ms)       touch verb: touch_down, hold ms, touch_up
    ("push_blob", path) push_file verb: stream the local .rbc over BYTECODE_RX
    ("reject", why)     cannot run on hardware (sim-only verb, oversize line)
    ("verb", line)      send as-is over CONSOLE_RX
    """
    stripped = line.strip()
    if not stripped or stripped.startswith("#"):
        return ("skip", None)

    parts = stripped.split()
    verb = parts[0]

    if verb == "wait":
        return ("sleep", int(parts[1]))
    if verb == "touch":
        return ("touch", int(parts[1]) if len(parts) > 1 else TOUCH_TAP_MS)
    if verb == "push_file":
        return ("push_blob", parts[1])
    if verb in SIM_ONLY_VERBS:
        return ("reject", "sim-only verb")
    if len(stripped.encode()) > RX_MAX:
        return ("reject", f"line exceeds the {RX_MAX}-byte RX write (max 120)")
    return ("verb", stripped)


class Console:
    """One connection, one verb at a time, replies in order.

    The ring's protocol is strictly one reply line per verb line, so a
    single asyncio.Queue of reassembled lines is a complete client.
    """

    def __init__(self) -> None:
        self._client = None
        self._lines: asyncio.Queue[str] = asyncio.Queue()
        self._reasm = Reassembler()

    async def open(self, query: str | None, timeout: float = 30.0, log=None) -> str:
        from bleak import BleakClient

        from .transport import find_device

        hit = await find_device(query, timeout=timeout, log=log)
        client = BleakClient(hit.device if hit.device is not None else hit.address)
        try:
            await client.connect()
        except Exception as e:
            # Bench X0: a gated ring refusing an unbonded host drops the
            # link DURING connect (macOS attempts the pair mid-discovery;
            # the closed window refuses it) — the raw error is a mute
            # "disconnected". Same fix either way; say so.
            raise ConsoleError(STALE_BOND_HINT.format(
                who=hit.name or hit.address, err=e)) from e
        import time
        connected_at = time.monotonic()
        try:
            await client.start_notify(TX_UUID, self._on_notify)
        except Exception as first:
            # Prime-the-bond (A7): on a gated ring the FIRST touch of an
            # encrypted characteristic fails while the OS elevates the
            # link from the stored bond — nothing queues behind pairing.
            # Wait out the elevation and retry once.
            await asyncio.sleep(2.0)
            try:
                await client.start_notify(TX_UUID, self._on_notify)
            except Exception as e:
                await client.disconnect()
                if time.monotonic() - connected_at < 4.0:
                    raise ConsoleError(STALE_BOND_HINT.format(
                        who=hit.name or hit.address, err=e)) from e
                raise ConsoleError(
                    f"console service not reachable on {hit.name or hit.address} "
                    f"(is the Stage-2 image flashed?): {e}"
                ) from e
        self._client = client
        return hit.name or hit.address

    def _on_notify(self, _handle, data: bytearray) -> None:
        for line in self._reasm.feed(bytes(data)):
            self._lines.put_nowait(line)

    async def verb(self, line: str, timeout: float = 10.0) -> str:
        if self._client is None:
            raise ConsoleError("console is not open")
        payload = line.encode()
        if len(payload) > RX_MAX:
            raise ConsoleError(f"verb line is {len(payload)} bytes; RX takes at most {RX_MAX}")
        # Never risk the receiver's long-write assert: the payload must fit
        # one ATT write (MTU-3). CoreBluetooth negotiates >=185 unprompted.
        mtu = getattr(self._client, "mtu_size", 23) or 23
        if len(payload) > mtu - 3:
            raise ConsoleError(f"verb line ({len(payload)} B) exceeds the negotiated MTU-3 ({mtu - 3} B)")
        await self._client.write_gatt_char(RX_UUID, payload, response=True)
        try:
            return await asyncio.wait_for(self._lines.get(), timeout)
        except asyncio.TimeoutError:
            raise ConsoleError(f"no reply to {line.split()[0]!r} within {timeout:.0f}s") from None

    async def push_blob(self, blob: bytes, timeout: float = 20.0) -> str:
        """Stream a compiled .rbc over the bytecode characteristic; return
        the ring's verdict line ("OK push ready N" / "ERR push ...")."""
        if self._client is None:
            raise ConsoleError("console is not open")
        mtu = getattr(self._client, "mtu_size", 23) or 23
        frames = push_frames(blob, chunk=mtu - 3)
        # prologue with response (orders the stream); chunks without
        await self._client.write_gatt_char(BC_UUID, frames[0], response=True)
        for frame in frames[1:]:
            await self._client.write_gatt_char(BC_UUID, frame, response=False)
        try:
            return await asyncio.wait_for(self._lines.get(), timeout)
        except asyncio.TimeoutError:
            raise ConsoleError(f"no push verdict within {timeout:.0f}s") from None

    async def run_cmds(self, path: str, log) -> tuple[int, int]:
        """Run a .cmds file against the ring. Returns (verbs_ok, verbs_total).

        Mirrors the emulator harness: stop at the first ERR reply.
        """
        ok = total = 0
        with open(path, "r", encoding="utf-8") as f:
            for lineno, raw in enumerate(f, 1):
                kind, detail = translate(raw)
                if kind == "skip":
                    continue
                if kind == "reject":
                    raise ConsoleError(f"{path}:{lineno}: {raw.strip()!r}: {detail}")
                if kind == "sleep":
                    await asyncio.sleep(detail / 1000.0)
                    continue
                if kind == "push_blob":
                    with open(detail, "rb") as bf:
                        blob = bf.read()
                    total += 1
                    reply = await self.push_blob(blob)
                    log.info("push_file %s (%d B) -> %s", detail, len(blob), reply)
                    if reply.startswith("ERR"):
                        return (ok, total)
                    ok += 1
                    continue
                if kind == "touch":
                    for step in (f"touch_down", None, "touch_up"):
                        if step is None:
                            await asyncio.sleep(detail / 1000.0)
                            continue
                        total += 1
                        reply = await self.verb(step)
                        log.info("%s -> %s", step, reply)
                        if reply.startswith("ERR"):
                            return (ok, total)
                        ok += 1
                    continue
                total += 1
                reply = await self.verb(detail)
                log.info("%s -> %s", detail, reply)
                if reply.startswith("ERR"):
                    return (ok, total)
                ok += 1
        return (ok, total)

    async def close(self) -> None:
        if self._client is not None:
            try:
                await self._client.disconnect()
            finally:
                self._client = None
