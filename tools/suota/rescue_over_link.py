#!/usr/bin/env python3
"""Rescue flash over an EXISTING CoreBluetooth link.

When the ring is bonded and held by macOS as a keyboard, it stops
advertising, so `sr08 push` (which scans by name) can't find it. But the
Mac already holds one live, ENCRYPTED link to it, with every service --
including SUOTA -- available. This tool retrieves that already-connected
peripheral via CoreBluetooth's retrievePeripheralsWithIdentifiers: (no
scan), hands it to bleak so connect() rides the existing link, and runs
the normal SUOTA push over it. No new security handshake happens (the link
is already encrypted), so ON_CONNECT can't drop us.

Usage (from the repo root):
    uv run --project tools/suota python tools/suota/rescue_over_link.py --probe
    uv run --project tools/suota python tools/suota/rescue_over_link.py --go

--probe only retrieves and prints; --go actually flashes (to the oldest
bank, so a failure leaves the running firmware untouched -- dual-bank).
"""
import argparse
import asyncio
import logging
import sys

from Foundation import NSUUID
from CoreBluetooth import CBUUID
from bleak.backends.corebluetooth.CentralManagerDelegate import CentralManagerDelegate
from bleak.backends.device import BLEDevice

from sr08_suota import image, transport

RING_UUID = "834A4693-5B62-2453-C27C-2F54396E99F4"   # from the bench push logs
SUOTA_SERVICE_16BIT = "FEF5"
DEFAULT_IMAGE = "build/target/output.bin"


class Opts:
    """Mirrors the attributes transport.push reads off the argparse args."""
    def __init__(self, device):
        self.device = device
        self.bank_value = 0          # oldest bank (the normal, safe target)
        self.block_size = 240
        self.chunk_delay_ms = 20
        self.force_chunk_20 = False
        self.retries = 0
        self.timeout = 30.0
        self.ignore_crc_error = False
        self.no_reboot = False


def retrieve_ring(delegate, ring_uuid, log):
    """Return the connected ring's CBPeripheral, or None."""
    uuid = NSUUID.alloc().initWithUUIDString_(ring_uuid)
    peris = list(delegate.central_manager.retrievePeripheralsWithIdentifiers_([uuid]) or [])
    log.info("retrievePeripheralsWithIdentifiers(%s) -> %d", ring_uuid, len(peris))
    if not peris:
        svc = CBUUID.UUIDWithString_(SUOTA_SERVICE_16BIT)
        peris = list(delegate.central_manager.retrieveConnectedPeripheralsWithServices_([svc]) or [])
        log.info("retrieveConnectedPeripheralsWithServices(%s) -> %d", SUOTA_SERVICE_16BIT, len(peris))
    return peris[0] if peris else None


async def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--go", action="store_true", help="actually flash (default is probe-only)")
    ap.add_argument("--probe", action="store_true", help="retrieve and print only (default)")
    ap.add_argument("--image", default=DEFAULT_IMAGE)
    ap.add_argument("--uuid", default=RING_UUID, help="override the ring's CoreBluetooth UUID")
    args = ap.parse_args(argv)

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    log = logging.getLogger("rescue")

    delegate = CentralManagerDelegate.alloc().init()   # binds to THIS loop; waits for power-on
    if delegate is None:
        log.error("could not create a CoreBluetooth central manager")
        return 1

    peripheral = retrieve_ring(delegate, args.uuid, log)
    if peripheral is None:
        log.error("ring not retrievable -- is the Mac still connected to it (Bluetooth menu shows SR08)?")
        return 1

    addr = peripheral.identifier().UUIDString()
    name = peripheral.name() or "ATC_SR08"
    state = peripheral.state()   # 2 == CBPeripheralStateConnected
    log.info("found peripheral: name=%s addr=%s state=%d (2=connected)", name, addr, state)

    if not args.go:
        log.info("probe only. Re-run with --go to flash %s over this link.", args.image)
        return 0

    img = image.load(args.image)
    log.info("flashing %s (%d bytes, version %s) to the oldest bank over the existing link",
             args.image, len(img.data), img.version)
    device = BLEDevice(addr, name, (peripheral, delegate))
    summary = await transport.push(img.data, Opts(device), log, device=device)
    log.info("SUCCESS: %s", summary)
    return 0


if __name__ == "__main__":
    sys.exit(asyncio.run(main(sys.argv[1:])))
