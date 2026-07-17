"""sr08 - the SR08 ring SUOTA CLI (spec: docs/superpowers/specs/2026-07-16-phase1a-suota-cli-design.md).

argparse, confirmation prompts, and logging live here; all BLE work is in
transport.py. Every run mirrors its console output to a timestamped file
under docs/bench-logs/ (resolved relative to the CWD - run from the repo
root, which is what `make scan` / `make flash` do).
"""
import argparse
import asyncio
import datetime
import logging
import os

from bleak.exc import BleakError

from . import image, transport

LOG_DIR = os.path.join("docs", "bench-logs")


def setup_logging(command: str) -> logging.Logger:
    os.makedirs(LOG_DIR, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    path = os.path.join(LOG_DIR, f"{stamp}-{command}.log")
    log = logging.getLogger("sr08")
    log.setLevel(logging.DEBUG)
    console = logging.StreamHandler()
    console.setLevel(logging.INFO)
    console.setFormatter(logging.Formatter("%(message)s"))
    filehandler = logging.FileHandler(path)
    filehandler.setLevel(logging.DEBUG)
    filehandler.setFormatter(logging.Formatter("%(asctime)s %(levelname)-7s %(message)s"))
    log.addHandler(console)
    log.addHandler(filehandler)
    log.info("log file: %s", path)
    return log


def cmd_scan(args, log) -> int:
    hits = asyncio.run(transport.scan(timeout=args.timeout, all_devices=args.all))
    if not hits:
        log.info("no devices found in %.0fs%s", args.timeout,
                 "" if args.all else " (names containing SR08 - try --all)")
        return 1
    for h in hits:
        log.info("%s  RSSI %4d  %s", h.address, h.rssi, h.name or "(no name)")
        log.info("    %s", h.details)
    return 0


def cmd_info(args, log) -> int:
    hit, dump = asyncio.run(transport.enumerate_gatt(args.device, args.timeout, log))
    log.info("GATT table for %s (%s):\n%s", hit.name or "(no name)", hit.address, dump)
    return 0


def cmd_push(args, log) -> int:
    img = image.load(args.image, force=args.force)
    if args.force:
        problems = image.validate(img)
        if problems:
            log.warning("--force: flashing despite: %s", "; ".join(problems))
    n_blocks = -(-len(img.data) // args.block_size)
    log.info("image: %s - %d bytes (%d code + 64 header + %d pad), version %s, %d blocks of %d",
             args.image, len(img.data), img.code_size, len(img.data) - img.code_size - 64,
             img.version, n_blocks, args.block_size)

    args.bank_value = {"oldest": 0, "1": 1, "2": 2}[args.bank]

    # One event loop for resolve -> confirm -> push: the discovered BLEDevice
    # is reused for the connection (no re-scan race - the ring advertises
    # sparsely), and CoreBluetooth delegates are bound to the loop that made them.
    async def flow():
        hit = await transport.find_device(args.device, timeout=10.0)
        if not args.yes:
            built = datetime.datetime.fromtimestamp(img.timestamp)
            print()
            print("About to flash:")
            print(f"  target  {hit.name or '(no name)'}  {hit.address}  RSSI {hit.rssi}")
            print(f"  image   {args.image}  ({len(img.data)} bytes, version {img.version}, built {built})")
            print(f"  bank    {args.bank}")
            print("  REMINDER: images without our OTA display-blank flash best with the display DARK (test-mode lesson).")
            answer = await asyncio.to_thread(input, "Proceed? [y/N] ")
            if answer.strip().lower() != "y":
                log.info("aborted at confirmation prompt")
                return None
        return await transport.push(img.data, args, log, device=hit.device)

    summary = asyncio.run(flow())
    if summary is None:
        return 1
    log.info("SUCCESS: %d bytes in %d blocks, %.1fs (%.0f B/s), final status %s, attempt %d",
             summary["bytes"], summary["blocks"], summary["seconds"],
             summary["bytes"] / summary["seconds"] if summary["seconds"] else 0.0,
             summary["final"], summary["attempt"])
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(prog="sr08", description="SR08 ring SUOTA CLI")
    sub = ap.add_subparsers(dest="command", required=True)

    sp = sub.add_parser("scan", help="scan for advertising rings")
    sp.add_argument("--all", action="store_true", help="show every BLE device, not just names containing SR08")
    sp.add_argument("--timeout", type=float, default=5.0, help="scan duration in seconds (default 5)")

    ip = sub.add_parser("info", help="connect and dump the full GATT table")
    ip.add_argument("device", help="device name substring or CoreBluetooth UUID")
    ip.add_argument("--timeout", type=float, default=5.0, help="scan duration in seconds (default 5)")

    pp = sub.add_parser("push", help="flash a SUOTA image")
    pp.add_argument("image", help="packed OTA image (make ota output)")
    pp.add_argument("--device", help="device name substring or UUID (default: the single SR08 in range)")
    pp.add_argument("--bank", choices=["oldest", "1", "2"], default="oldest", help="image bank (default oldest)")
    pp.add_argument("--block-size", type=int, default=240, help="SUOTA block size, 1-240 (default 240)")
    pp.add_argument("--chunk-delay-ms", type=int, default=20,
                    help="pacing delay after each chunk write (default 20; 0 disables and can overrun the receiver)")
    pp.add_argument("--force-chunk-20", action="store_true", help="use the iOS app's conservative 20-byte chunks")
    pp.add_argument("--retries", type=int, default=0, help="full-transfer reattempts after failure (default 0)")
    pp.add_argument("--ignore-crc-error", action="store_true",
                    help="reboot even if the image-end verdict includes CRC_ERR (DANGEROUS: a corrupt bank + "
                         "reboot is how rings land in factory test mode)")
    pp.add_argument("--no-reboot", action="store_true", help="do not send REBOOT after a successful transfer")
    pp.add_argument("--timeout", type=float, default=30.0, help="per-status-wait timeout in seconds (default 30)")
    pp.add_argument("--force", action="store_true", help="flash despite image-validation failures (never skips confirmation)")
    pp.add_argument("--yes", action="store_true", help="skip the confirmation prompt (never skips validation)")

    args = ap.parse_args(argv)
    if args.command == "push":
        if not 1 <= args.block_size <= 240:
            ap.error("--block-size must be 1-240 (the receiver's block buffer is 240 bytes)")
        if args.chunk_delay_ms < 0 or args.retries < 0:
            ap.error("--chunk-delay-ms and --retries must be >= 0")

    log = setup_logging(args.command)
    handler = {"scan": cmd_scan, "info": cmd_info, "push": cmd_push}[args.command]
    try:
        return handler(args, log)
    except KeyboardInterrupt:
        log.error("interrupted by user")
        return 130
    except (image.ImageError, transport.DeviceError, transport.PushError, BleakError) as e:
        log.error("%s", e)
        return 1
