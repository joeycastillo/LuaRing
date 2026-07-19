"""BLE transport for the SR08 SUOTA CLI. All bleak usage lives here.

Push sequence per the vendored SDK receiver (app_suotar.c):
MEM_DEV -> IMG_STARTED notification -> GPIO_MAP -> PATCH_LEN -> PATCH_DATA
blocks (write-without-response chunks) -> PATCH_LEN rewrite before a short
final block (receiver raises PATCH_LEN_ERR otherwise) -> IMG_END -> final
status -> REBOOT (receiver disconnects then resets, app_suotar.c:237-249).

No automated tests - this is the thin rind around bleak; its test is the
bench (spec section 8).
"""
import asyncio
import time
from dataclasses import dataclass

from bleak import BleakClient, BleakScanner
from bleak.exc import BleakError

from . import protocol

DEFAULT_NAME_FILTER = "SR08"
SUOTA_SERVICE_16BIT = "FEF5"   # the ring always exposes this (console+SUOTA)


class DeviceError(Exception):
    pass


class PushError(Exception):
    pass


@dataclass
class ScanHit:
    address: str
    name: str
    rssi: int
    details: str
    device: object = None  # the bleak BLEDevice - connecting with it skips any re-scan


async def scan(timeout: float = 5.0, all_devices: bool = False) -> list[ScanHit]:
    """Advertise-scan. Default filters to names containing SR08 (spec section 4)."""
    found = await BleakScanner.discover(timeout=timeout, return_adv=True)
    hits = []
    for device, adv in found.values():
        name = adv.local_name or device.name or ""
        if not all_devices and DEFAULT_NAME_FILTER not in name.upper():
            continue
        # CoreBluetooth exposes parsed advertising fields, not the raw PDU;
        # dump all of them - that is the test-mode provenance diagnostic.
        details = (
            f"local_name={adv.local_name!r}"
            f" service_uuids={adv.service_uuids}"
            f" manufacturer_data={{{', '.join(f'0x{k:04x}: {v.hex()}' for k, v in adv.manufacturer_data.items())}}}"
            f" service_data={{{', '.join(f'{k}: {v.hex()}' for k, v in adv.service_data.items())}}}"
            f" tx_power={adv.tx_power}"
        )
        hits.append(ScanHit(device.address, name, adv.rssi, details, device))
    hits.sort(key=lambda h: h.rssi, reverse=True)
    return hits


def _matches_request(name: str, address: str, query: str | None) -> bool:
    """Does a candidate (by name + address) satisfy the request? One predicate
    so held-link and advertise-scan resolution agree on identity. No query =>
    the default SR08 name filter; a query matches the address exactly or the
    name as a case-insensitive substring."""
    if query:
        q = query.upper()
        return address.upper() == q or (bool(name) and q in name.upper())
    return DEFAULT_NAME_FILTER in name.upper()


def retrieve_held_device(query: str | None, log=None) -> "ScanHit | None":
    """macOS only: if the Mac already holds a live link to the ring, return a
    ScanHit that rides it -- no scan.

    A bonded ring auto-grabbed by macOS stops advertising, so an advertise-
    scan can never see it; but the held link itself is live and every service
    on it (console, SUOTA) works. This is the same trick rescue_over_link.py
    uses, folded into the normal resolution path so the whole CLI works
    against a bonded ring. Returns None on any non-CoreBluetooth platform, or
    when nothing suitable is held (caller then falls back to scan).

    The CentralManagerDelegate created here TRAVELS WITH the peripheral inside
    the BLEDevice details tuple -- bleak's CoreBluetooth backend needs that
    exact delegate to connect() onto the existing link.
    """
    try:
        from Foundation import NSUUID
        from CoreBluetooth import CBUUID
        from bleak.backends.corebluetooth.CentralManagerDelegate import CentralManagerDelegate
        from bleak.backends.device import BLEDevice
    except Exception:
        return None  # not macOS / CoreBluetooth: scan is the only path

    try:
        delegate = CentralManagerDelegate.alloc().init()   # blocks until powered-on
    except Exception:
        return None
    if delegate is None:
        return None
    cm = delegate.central_manager

    peris = []
    # A UUID query resolves precisely and instantly.
    if query:
        try:
            uid = NSUUID.alloc().initWithUUIDString_(query)
        except Exception:
            uid = None
        if uid is not None:
            peris = list(cm.retrievePeripheralsWithIdentifiers_([uid]) or [])
    # Otherwise (or if the UUID query matched nothing held), ask which
    # currently-connected peripherals expose the ring's SUOTA service.
    if not peris:
        svc = CBUUID.UUIDWithString_(SUOTA_SERVICE_16BIT)
        peris = list(cm.retrieveConnectedPeripheralsWithServices_([svc]) or [])

    for p in peris:
        name = p.name() or ""
        addr = p.identifier().UUIDString()
        # Name-check closes the coarse by-service match (FEF5 is not unique to
        # the ring) and honors an explicit --device query.
        if not _matches_request(name, addr, query):
            continue
        if log:
            log.info("riding the macOS-held link to %s (%s) -- no scan", name or "(no name)", addr)
        device = BLEDevice(addr, name or DEFAULT_NAME_FILTER, (p, delegate))
        return ScanHit(addr, name, 0, "held-link (bonded, not advertising)", device)
    return None


async def find_device(query: str | None, timeout: float = 5.0, log=None) -> ScanHit:
    """Resolve a device by UUID/name substring, or the single SR08 in range.

    A bonded ring held by macOS does not advertise, so try that held link
    first (instant) before falling back to an advertise-scan for an unbonded
    or idle ring. Never guesses.
    """
    held = retrieve_held_device(query, log)
    if held is not None:
        return held
    hits = await scan(timeout=timeout, all_devices=query is not None)
    matches = [h for h in hits if _matches_request(h.name, h.address, query)]
    if len(matches) == 1:
        return matches[0]
    if not matches:
        raise DeviceError(
            f"no device matching {query or DEFAULT_NAME_FILTER!r} found in "
            f"{timeout:.0f}s scan (and no macOS-held link)")
    listing = "\n".join(f"  {h.address}  RSSI {h.rssi:4d}  {h.name}" for h in matches)
    raise DeviceError(f"{len(matches)} candidates - pass --device to disambiguate:\n{listing}")


async def gatt_dump(client: BleakClient) -> str:
    """Walk every service/characteristic/descriptor; read the readable values."""
    lines = []
    for service in client.services:
        lines.append(f"service {service.uuid}  ({service.description})")
        for char in service.characteristics:
            props = ",".join(char.properties)
            lines.append(f"  char {char.uuid}  handle=0x{char.handle:04x}  [{props}]  ({char.description})")
            if "read" in char.properties:
                try:
                    value = bytes(await client.read_gatt_char(char))
                    text = value.decode("ascii") if value and all(32 <= b < 127 for b in value) else ""
                    lines.append(f"    value: {value.hex()}" + (f"  {text!r}" if text else ""))
                except (BleakError, asyncio.TimeoutError) as e:
                    lines.append(f"    value: <read failed: {e}>")
            for desc in char.descriptors:
                lines.append(f"    descriptor {desc.uuid}  handle=0x{desc.handle:04x}")
    return "\n".join(lines)


async def enumerate_gatt(query: str, timeout: float, log) -> tuple[ScanHit, str]:
    hit = await find_device(query, timeout, log=log)
    log.info("connecting to %s (%s, RSSI %d)", hit.name or "(no name)", hit.address, hit.rssi)
    client = BleakClient(hit.device if hit.device is not None else hit.address)
    await client.connect()
    try:
        dump = await gatt_dump(client)
    finally:
        await client.disconnect()
    return hit, dump


class SuotaSession:
    """Status-notification plumbing around one connected client."""

    def __init__(self, client: BleakClient, log):
        self.client = client
        self.log = log
        self.statuses: asyncio.Queue = asyncio.Queue()

    async def start(self):
        await self.client.start_notify(protocol.SERV_STATUS_UUID, self._on_status)

    def _on_status(self, _char, data: bytearray):
        code = data[0] if data else -1
        self.log.info("status notification: 0x%02x %s", code, protocol.decode_status(code))
        self.statuses.put_nowait(code)

    async def write_ctrl(self, uuid: str, value: bytes):
        self.log.debug("write %s = %s", uuid, value.hex())
        await self.client.write_gatt_char(uuid, value, response=True)

    async def await_status(self, wanted: int, timeout: float):
        """Wait for a specific status; error statuses raise, benign ones are skipped."""
        while True:
            try:
                code = await asyncio.wait_for(self.statuses.get(), timeout)
            except asyncio.TimeoutError:
                raise PushError(f"timeout ({timeout:.0f}s) waiting for {protocol.decode_status(wanted)}")
            if code == wanted:
                return
            if protocol.is_error(code):
                raise PushError(f"ring reported {protocol.decode_status(code)}")

    async def next_status(self, timeout: float) -> int:
        try:
            return await asyncio.wait_for(self.statuses.get(), timeout)
        except asyncio.TimeoutError:
            raise PushError(f"timeout ({timeout:.0f}s) waiting for final status")

    def check_errors(self):
        """Drain queued notifications; raise on any error status."""
        while not self.statuses.empty():
            code = self.statuses.get_nowait()
            if protocol.is_error(code):
                raise PushError(f"ring reported {protocol.decode_status(code)}")

    def drain_stale(self, log) -> list:
        """Empty the queue without raising - mid-transfer notifications must not
        pollute the image-end verdict. Each was already logged on arrival."""
        stale = []
        while not self.statuses.empty():
            stale.append(self.statuses.get_nowait())
        if stale:
            log.info("drained %d stale status notification(s) before IMG_END: %s",
                     len(stale), ", ".join(protocol.decode_status(c) for c in stale))
        return stale

    async def collect_finals(self, timeout: float, settle: float = 1.5) -> list:
        """Statuses in response to IMG_END: wait for the first, then keep
        collecting until the ring goes quiet for `settle` seconds. The stock
        receiver can emit several notifications around image end; the verdict
        must consider all of them, not the first queued."""
        finals = [await self.next_status(timeout)]
        while True:
            try:
                finals.append(await asyncio.wait_for(self.statuses.get(), settle))
            except asyncio.TimeoutError:
                return finals


async def _read_patch_data_char_size(client: BleakClient, log):
    """SUOTA 1.3 rings advertise their PATCH_DATA write capacity; honor it if present."""
    char = client.services.get_characteristic(protocol.PATCH_DATA_CHAR_SIZE_UUID)
    if char is None:
        return None
    try:
        raw = bytes(await client.read_gatt_char(char))
        value = int.from_bytes(raw[:2], "little")
        log.info("SUOTA 1.3 PATCH_DATA_CHAR_SIZE = %d", value)
        return value or None
    except (BleakError, asyncio.TimeoutError):
        return None


async def _abort(client: BleakClient, log):
    """Best-effort SERVICE_EXIT so the receiver resets instead of dangling (spec section 6.3)."""
    try:
        if client.is_connected:
            await client.write_gatt_char(
                protocol.MEM_DEV_UUID,
                protocol.command_word(protocol.CMD_SERVICE_EXIT),
                response=True,
            )
            log.info("SERVICE_EXIT written - receiver exited SUOTA cleanly")
    except (BleakError, asyncio.TimeoutError) as e:
        log.warning("abort write failed: %s", e)


async def push(image_data: bytes, opts, log, device=None) -> dict:
    """Full push with retry loop. opts attributes: device, bank_value, block_size,
    chunk_delay_ms, force_chunk_20, retries, strict_crc, no_reboot, timeout.

    Pass a pre-resolved BLEDevice (from find_device's ScanHit.device) to skip
    discovery entirely - the ring advertises sparsely, so every extra scan is
    a race we can lose. Must be called in the same event loop that discovered
    the device (CoreBluetooth delegates are loop-bound)."""
    attempts = opts.retries + 1
    last_error = None
    for attempt in range(1, attempts + 1):
        try:
            return await _push_once(image_data, opts, log, attempt, device)
        except (PushError, DeviceError, BleakError, asyncio.TimeoutError) as e:
            last_error = e
            log.error("attempt %d/%d failed: %s", attempt, attempts, e)
            if attempt < attempts:
                await asyncio.sleep(2.0)
    raise PushError(f"all {attempts} attempt(s) failed; last error: {last_error}")


async def _push_once(image_data: bytes, opts, log, attempt: int, device=None) -> dict:
    if device is None:
        hit = await find_device(opts.device)
        device = hit.device
        log.info("attempt %d: connecting to %s (%s, RSSI %d)", attempt, hit.name or "(no name)", hit.address, hit.rssi)
    else:
        log.info("attempt %d: connecting to %s (%s, pre-resolved)", attempt,
                 getattr(device, "name", None) or "(no name)", getattr(device, "address", "?"))
    disconnected = asyncio.Event()
    client = BleakClient(device, disconnected_callback=lambda _c: disconnected.set())
    await client.connect()
    completed = False
    rebooting = False
    started = time.monotonic()
    try:
        session = SuotaSession(client, log)
        try:
            await session.start()
        except Exception:
            # Prime-the-bond (A7): first gated touch may fail while the OS
            # elevates the link; one bounded retry.
            await asyncio.sleep(2.0)
            await session.start()

        chunk = 20 if opts.force_chunk_20 else max(20, client.mtu_size - 3)
        pd_size = await _read_patch_data_char_size(client, log)
        if pd_size:
            chunk = min(chunk, pd_size)
        log.info("MTU %d -> chunk size %d, block size %d, pacing %d ms/chunk",
                 client.mtu_size, chunk, opts.block_size, opts.chunk_delay_ms)

        await session.write_ctrl(protocol.MEM_DEV_UUID, protocol.mem_dev_word(opts.bank_value))
        await session.await_status(protocol.STATUS_IMG_STARTED, opts.timeout)
        await session.write_ctrl(protocol.GPIO_MAP_UUID, protocol.gpio_map_word())
        await session.write_ctrl(protocol.PATCH_LEN_UUID, protocol.patch_len_value(opts.block_size))

        blocks = list(protocol.iter_blocks(image_data, opts.block_size))
        current_len = opts.block_size
        # The vendor receiver (stock + factory test mode) ACKs every block with
        # CMP_OK - lockstep on that when available; it is real flow control.
        # SDK-based receivers (ATC's build, ours) send nothing per block, so
        # detect the dialect on block 1 and fall back to pure pacing.
        ack_mode = None
        for index, (offset, block) in enumerate(blocks):
            if disconnected.is_set():
                msg = f"disconnected before block {index + 1}/{len(blocks)} (offset {offset})"
                if time.monotonic() - started < 4.0 and index == 0:
                    msg += (" — the ~2s drop is the stale-bond signature: the host kept a "
                            "key the ring lost (or the ring is gated and unbonded). Forget "
                            "the ring in System Settings and re-pair via PAIr?, or enter "
                            "SAFE? on the ring for the unencrypted surface.")
                raise PushError(msg)
            if not ack_mode:
                session.check_errors()
            if len(block) != current_len:
                await session.write_ctrl(protocol.PATCH_LEN_UUID, protocol.patch_len_value(len(block)))
                current_len = len(block)
                log.info("PATCH_LEN rewritten to %d for the final block", len(block))
            for piece in protocol.chunks(block, chunk):
                await client.write_gatt_char(protocol.PATCH_DATA_UUID, piece, response=False)
                if opts.chunk_delay_ms:
                    await asyncio.sleep(opts.chunk_delay_ms / 1000)
            if ack_mode or ack_mode is None:
                try:
                    await session.await_status(protocol.STATUS_CMP_OK, 2.0 if ack_mode is None else 10.0)
                    if ack_mode is None:
                        ack_mode = True
                        log.info("receiver ACKs each block with CMP_OK - lockstep flow control on")
                except PushError as e:
                    if ack_mode is None and str(e).startswith("timeout"):
                        ack_mode = False
                        log.info("no per-block ACK within 2s (SDK-style receiver) - relying on pacing")
                    else:
                        raise PushError(f"block {index + 1}/{len(blocks)} (offset {offset}): {e}")
            done = offset + len(block)
            log.info("block %3d/%d  offset %6d  %3d bytes  %5.1f%%  %6.1fs%s",
                     index + 1, len(blocks), offset, len(block),
                     100.0 * done / len(image_data), time.monotonic() - started,
                     "  ACK" if ack_mode else "")

        session.drain_stale(log)
        await session.write_ctrl(protocol.MEM_DEV_UUID, protocol.command_word(protocol.CMD_IMG_END))
        finals = await session.collect_finals(opts.timeout)
        sequence = ", ".join(protocol.decode_status(f) for f in finals)
        all_acked = ack_mode is True  # lockstep: every block individually acknowledged
        log.info("image-end status sequence: %s%s", sequence,
                 f"  (all {len(blocks)} blocks individually ACKed)" if all_acked else "")

        crc_err = protocol.STATUS_CRC_ERR in finals
        other_errors = [f for f in finals if protocol.is_error(f) and f != protocol.STATUS_CRC_ERR]
        cmp_ok = protocol.STATUS_CMP_OK in finals
        if other_errors:
            raise PushError(f"image-end verdict: {sequence} - NOT rebooting; the running firmware is untouched")
        if crc_err and not opts.ignore_crc_error:
            evidence = (f"all {len(blocks)} blocks were individually ACKed, which points at the historical "
                        "cosmetic end-of-transfer CRC quirk" if all_acked
                        else "the transfer was NOT fully acknowledged, so the CRC_ERR is likely genuine")
            raise PushError(
                f"image-end verdict: {sequence} - the receiver flagged CRC_ERR ({evidence}). "
                "NOT rebooting; the running firmware is untouched. A corrupt bank + reboot is how rings land in "
                "factory test mode. If you have independent reason to trust this transfer, rerun with --ignore-crc-error."
            )
        if not (cmp_ok or all_acked):
            raise PushError(f"image-end verdict: {sequence} - no CMP_OK seen; NOT rebooting")
        if crc_err:
            log.warning("CRC_ERR in the image-end sequence - proceeding on --ignore-crc-error")
        log.info("image-end verdict: accepted (%s)", sequence)
        completed = True

        if not opts.no_reboot:
            # Let the receiver finish any in-flight flash writes before resetting;
            # an instant reboot after the last status is a suspect in the
            # 2026-07-16 test-mode reentry (hardware-reference section 7a).
            await asyncio.sleep(2.0)
            log.info("sending REBOOT (the ring disconnects, then resets)")
            rebooting = True
            try:
                await session.write_ctrl(protocol.MEM_DEV_UUID, protocol.command_word(protocol.CMD_REBOOT))
            except (BleakError, asyncio.TimeoutError):
                pass  # the disconnect races the write ack - that IS the reboot

        return {
            "blocks": len(blocks),
            "bytes": len(image_data),
            "seconds": time.monotonic() - started,
            "final": sequence,
            "attempt": attempt,
        }
    except asyncio.CancelledError:
        log.warning("interrupted - aborting cleanly")
        await _abort(client, log)
        raise
    except Exception:
        if not completed:
            await _abort(client, log)
        raise
    finally:
        if client.is_connected and not rebooting:
            await client.disconnect()
