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
from .console import ConsoleError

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


def _push_script(args, log) -> int:
    """Stage a script on the ring over the console (RAM, volatile): compile
    a .lua (or read a .rbc), send the push verbs, optionally run it."""
    from . import console as con

    try:
        if args.image.endswith(".lua"):
            from . import lang
            with open(args.image, "r", encoding="utf-8") as f:
                source = f.read()
            blob = lang.compile(source)
            log.info("compiled %s: %d bytes of bytecode", args.image, len(blob))
        else:
            with open(args.image, "rb") as f:
                blob = f.read()
    except OSError as e:
        log.error("%s", e)
        return 1
    except Exception as e:  # lang.LangError carries the line; print and stop
        log.error("%s: %s", args.image, e)
        return 1

    async def go():
        c = con.Console()
        name = await c.open(args.device, timeout=args.timeout, log=log)
        log.debug("connected: %s", name)
        try:
            reply = await c.push_blob(blob)
            log.info("push %d B -> %s", len(blob), reply)
            if reply.startswith("ERR"):
                return 1
            if args.run:
                reply = await c.verb("run")
                log.info("run -> %s", reply)
                return 0 if reply.startswith("OK") else 1
        finally:
            await c.close()
        return 0

    return asyncio.run(go())


def cmd_push(args, log) -> int:
    if args.image.endswith((".lua", ".rbc")):
        if getattr(args, "open", False):
            log.error("--open flashes firmware; a script push never reboots (nothing to arm)")
            return 1
        return _push_script(args, log)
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
    # 30 s scan, not 10: a tripped or idle ring advertises sparsely enough that
    # a 10 s window loses the race (bench 2026-07-18).
    async def flow():
        hit = await transport.find_device(args.device, timeout=30.0, log=log)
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
        if args.open:
            from . import console as con
            c = con.Console()
            await c.open(args.device, timeout=args.timeout, log=log)
            try:
                reply = await c.verb("safe")
            finally:
                await c.close()
            log.info("safe armed -> %s", reply)
            if not reply.startswith("OK"):
                log.error("could not arm SAFE; aborting before the flash")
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


def cmd_verb(args, log) -> int:
    from . import console as con

    async def go():
        c = con.Console()
        name = await c.open(args.device, timeout=args.timeout, log=log)
        log.debug("connected: %s", name)
        try:
            reply = await c.verb(args.line)
        finally:
            await c.close()
        log.info("%s", reply)
        return 0 if reply.startswith("OK") else 1

    return asyncio.run(go())


def cmd_console(args, log) -> int:
    from . import console as con

    async def go():
        c = con.Console()
        name = await c.open(args.device, timeout=args.timeout, log=log)
        log.info("connected: %s -- one verb per line; quit/EOF exits", name)
        try:
            while True:
                try:
                    line = await asyncio.to_thread(input, "> ")
                except EOFError:
                    break
                line = line.strip()
                if not line:
                    continue
                if line in ("quit", "exit"):
                    break
                log.info("%s", await c.verb(line))
        finally:
            await c.close()
        return 0

    return asyncio.run(go())


def cmd_run(args, log) -> int:
    from . import console as con

    async def go():
        c = con.Console()
        name = await c.open(args.device, timeout=args.timeout, log=log)
        log.debug("connected: %s", name)
        try:
            ok, total = await c.run_cmds(args.file, log)
        finally:
            await c.close()
        if total and ok == total:
            log.info("PASS %s (%d verbs)", args.file, total)
            return 0
        log.error("FAIL %s (%d/%d verbs ok)", args.file, ok, total)
        return 1

    return asyncio.run(go())


def cmd_compile(args, log) -> int:
    from . import lang

    try:
        with open(args.source, "r", encoding="utf-8") as f:
            source = f.read()
    except OSError as e:
        log.error("%s", e)
        return 1
    try:
        blob = lang.compile(source)
    except lang.LangError as e:
        log.error("%s: %s", args.source, e)
        return 1
    out = args.output or (args.source.rsplit(".", 1)[0] + ".rbc")
    with open(out, "wb") as f:
        f.write(blob)
    log.info("%s -> %s (%d bytes)", args.source, out, len(blob))
    if args.disasm:
        from .lang import rbc
        for off, line in zip(rbc.disasm_offsets(blob), rbc.disasm(blob)):
            print(f"{off:5d}  {line}")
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

    pp = sub.add_parser("push", help="flash a SUOTA image, or stage a .lua/.rbc script over the console")
    pp.add_argument("image", help="packed OTA image (make ota output), or a .lua/.rbc script")
    pp.add_argument("--run", action="store_true",
                    help="after staging a script, send the run verb (script pushes only)")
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
    pp.add_argument("--open", action="store_true",
                    help="arm SAFE before flashing: the boot after this flash comes up "
                         "unencrypted, full surface, no HID (amendment A6)")

    vp = sub.add_parser("verb", help="send one device verb over the console service")
    vp.add_argument("line", help='the verb line, e.g. "display" or "text JOEY"')
    vp.add_argument("--device", help="device name substring or UUID (default: the single SR08 in range)")
    vp.add_argument("--timeout", type=float, default=30.0, help="scan timeout in seconds (default 30; sparse advertising)")

    cp = sub.add_parser("console", help="interactive verb REPL over the console service")
    cp.add_argument("--device", help="device name substring or UUID (default: the single SR08 in range)")
    cp.add_argument("--timeout", type=float, default=30.0, help="scan timeout in seconds (default 30)")

    rp = sub.add_parser("run", help="run a .cmds file against the ring (wait/touch translated, sim verbs rejected)")
    rp.add_argument("file", help="the .cmds file")
    rp.add_argument("--device", help="device name substring or UUID (default: the single SR08 in range)")
    rp.add_argument("--timeout", type=float, default=30.0, help="scan timeout in seconds (default 30)")

    lp = sub.add_parser("compile", help="compile a Lua-subset script to .rbc bytecode")
    lp.add_argument("source", help="the .lua source file")
    lp.add_argument("-o", "--output", help="output path (default: source with .rbc)")
    lp.add_argument("--disasm", action="store_true", help="print the bytecode disassembly")

    args = ap.parse_args(argv)
    if args.command == "push":
        if not 1 <= args.block_size <= 240:
            ap.error("--block-size must be 1-240 (the receiver's block buffer is 240 bytes)")
        if args.chunk_delay_ms < 0 or args.retries < 0:
            ap.error("--chunk-delay-ms and --retries must be >= 0")

    log = setup_logging(args.command)
    handler = {"scan": cmd_scan, "info": cmd_info, "push": cmd_push,
               "verb": cmd_verb, "console": cmd_console, "run": cmd_run,
               "compile": cmd_compile}[args.command]
    try:
        return handler(args, log)
    except KeyboardInterrupt:
        log.error("interrupted by user")
        return 130
    except (image.ImageError, transport.DeviceError, transport.PushError,
            ConsoleError, BleakError) as e:
        log.error("%s", e)
        return 1
