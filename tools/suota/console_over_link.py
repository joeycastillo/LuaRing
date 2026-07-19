#!/usr/bin/env python3
"""Console verbs over an EXISTING CoreBluetooth link (X0c bench tool).

Same trick as rescue_over_link.py, aimed at the console instead of SUOTA:
when macOS holds the ring (stale bond auto-grab), it never advertises, so
`sr08 verb` (scan-based) can't reach it -- but the held link itself is
live, and on an open (rung-1) ring every service on it works. Retrieve
the connected peripheral by UUID (no scan), ride the link with bleak,
and run verbs.

Usage (from tools/suota):
    uv run python console_over_link.py retprobe
    uv run python console_over_link.py retpaint safe reboot
A verb named `reboot` is fire-and-forget: the drop IS the reply.
"""
import argparse
import asyncio
import logging
import sys

from bleak import BleakClient
from bleak.backends.corebluetooth.CentralManagerDelegate import CentralManagerDelegate
from bleak.backends.device import BLEDevice

from sr08_suota.console import RX_UUID, TX_UUID, Reassembler
from rescue_over_link import RING_UUID, retrieve_ring


async def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("verbs", nargs="+", help="verb lines to send in order")
    ap.add_argument("--uuid", default=RING_UUID)
    ap.add_argument("--timeout", type=float, default=10.0)
    args = ap.parse_args(argv)

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(message)s")
    log = logging.getLogger("colink")

    delegate = CentralManagerDelegate.alloc().init()
    if delegate is None:
        log.error("could not create a CoreBluetooth central manager")
        return 1
    peripheral = retrieve_ring(delegate, args.uuid, log)
    if peripheral is None:
        log.error("ring not retrievable (Mac not holding it?)")
        return 1

    device = BLEDevice(peripheral.identifier().UUIDString(),
                       peripheral.name() or "ATC_SR08", (peripheral, delegate))
    client = BleakClient(device)
    await client.connect()
    log.info("riding the held link (connected=%s)", client.is_connected)

    lines: asyncio.Queue[str] = asyncio.Queue()
    reasm = Reassembler()

    def on_notify(_h, data):
        for line in reasm.feed(bytes(data)):
            lines.put_nowait(line)

    await client.start_notify(TX_UUID, on_notify)

    rc = 0
    for verb in args.verbs:
        await client.write_gatt_char(RX_UUID, verb.encode(), response=True)
        if verb.split()[0] == "reboot":
            print(f"{verb!r} -> (sent; the drop is the reply)")
            break
        try:
            reply = await asyncio.wait_for(lines.get(), args.timeout)
            print(f"{verb!r} -> {reply}")
        except asyncio.TimeoutError:
            print(f"{verb!r} -> NO REPLY in {args.timeout:.0f}s")
            rc = 1
            break
    try:
        await client.disconnect()
    except Exception:
        pass
    return rc


if __name__ == "__main__":
    sys.exit(asyncio.run(main(sys.argv[1:])))
