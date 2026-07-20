#!/usr/bin/env python3
"""PAR2860 explorer CLI: scan, ping, peek, and dump memory over the A00A
command channel. The pure logic is in explorer_cli.py / explorer_dump.py
(unit-tested); the BLE I/O is in explorer_ble.py (bench-only).

Examples:
  python3 explorer.py scan
  python3 explorer.py ping   <addr-or-name>
  python3 explorer.py peek   <addr-or-name> 0x0 64
  python3 explorer.py dump   <addr-or-name> 0x0 0x6000 rom.bin   # dump the ROM
"""
import argparse
import asyncio
import sys


def _log(msg):
    print(msg, file=sys.stderr)


async def cmd_scan(args):
    import explorer_ble
    hits = await explorer_ble.scan(timeout=args.timeout, all_devices=args.all)
    if not hits:
        print("no devices found")
        return 1
    for device, name, rssi, is_ring in hits:
        print("%-24s rssi=%-4s %s%s" % (device.address, rssi, name or "?",
                                        "  [A00A ring]" if is_ring else ""))
    return 0


async def _resolve_target(args):
    """Return the connect target: the explicit address, or — if omitted — the
    single A00A ring in range (else a clear error)."""
    if args.target:
        return args.target
    import explorer_ble
    from explorer_cli import choose_ring
    _log("no target given — scanning for a single A00A ring...")
    hits = await explorer_ble.scan(timeout=args.scan_timeout)
    device, name, _rssi, _ = choose_ring(hits)
    _log("using %s (%s)" % (device.address, name or "?"))
    return device


async def cmd_services(args):
    import explorer_ble
    target = await _resolve_target(args)
    client = explorer_ble.BleakClient(target)
    await client.connect()
    try:
        print(explorer_ble.describe_services(client))
    finally:
        await client.disconnect()
    return 0


async def cmd_probe(args):
    import explorer_ble
    target = await _resolve_target(args)
    client = explorer_ble.BleakClient(target)
    await client.connect()
    try:
        write_uuid = args.write_uuid
        if write_uuid is None:
            write_uuid, _ = explorer_ble._pick_chars(client)
        payload = bytes.fromhex(args.payload) if args.payload else b"PI"
        res = await explorer_ble.probe_channels(
            client, write_uuid, payload, raw=args.raw,
            response=args.write_response, timeout=args.reply_timeout, log=_log)
        from par2860_frame import unframe, FrameError
        def show(kind, uuid, data):
            extra = ""
            try:
                extra = "  inner=%r" % unframe(data)
            except FrameError:
                pass
            print("%-6s %s : %s%s" % (kind, uuid, data.hex(), extra))
        notifs, reads = res["notifications"], res["reads"]
        for uuid, data in notifs:
            show("NOTIFY", uuid, data)
        for uuid, data in reads:
            show("READ", uuid, data)
        if not notifs and not reads:
            print("nothing received or read back")
            return 1
        return 0
    finally:
        await client.disconnect()


async def cmd_map(args):
    import explorer_ble
    from par2860_frame import unframe, FrameError
    payload = bytes.fromhex(args.payload) if args.payload else b"PI"
    target = await _resolve_target(args)
    client = explorer_ble.BleakClient(target)
    await client.connect()
    try:
        res = await explorer_ble.map_channels(
            client, payload=payload, response=args.write_response,
            per_write_wait=args.wait, raw=args.raw, log=_log)
        results, dropped = res["results"], res["disconnected_by"]
        hit = False
        for write_uuid, events in results:
            print("write %s:" % write_uuid)
            if not events:
                print("    (nothing)")
            for src, data, _is_n in events:
                sig = ""
                try:
                    inner = unframe(data)
                    sig = "  inner=%r" % inner
                    if inner[:2] == b"PI":
                        sig += "  <<< OUR HANDLER (PING reply)"
                        hit = True
                except FrameError:
                    pass
                print("    %-52s %s%s" % (src, data.hex(), sig))
        if dropped:
            print("\n*** %s dropped the link (device rebooted) — that is the COMMAND channel." % dropped)
            return 0
        if hit:
            print("\nFOUND the command channel + reply channel above (marked).")
            return 0
        print("\nno handler signature and no reboot seen on any write char.")
        return 1
    finally:
        try:
            if client.is_connected:
                await client.disconnect()
        except Exception:
            pass


async def _with_link(args, fn):
    import explorer_ble
    target = await _resolve_target(args)
    client, link = await explorer_ble.connect(
        target, write_response=args.write_response,
        reply_timeout=args.reply_timeout,
        write_uuid=args.write_uuid, notify_uuid=args.notify_uuid, log=_log)
    try:
        async with link:
            return await fn(link)
    finally:
        await client.disconnect()


async def cmd_ping(args):
    async def go(link):
        r = await link.ping()
        print("PONG  version=0x%02x" % r["version"])
        return 0
    return await _with_link(args, go)


async def cmd_peek(args):
    async def go(link):
        data = await link.peek(args.addr, args.length)
        if len(data) != args.length:
            _log("warning: got %d/%d bytes" % (len(data), args.length))
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
        return 0 if len(data) == args.length else 2
    return await _with_link(args, go)


async def cmd_dump(args):
    from explorer_dump import dump_range
    async def go(link):
        data = await dump_range(link.peek, args.addr, args.length,
                                window=args.window, max_retries=args.retries, log=_log)
        with open(args.outfile, "wb") as f:
            f.write(data)
        _log("wrote %d bytes to %s" % (len(data), args.outfile))
        return 0
    return await _with_link(args, go)


def _int(s):
    return int(s, 0)


def main(argv=None):
    argv = argv if argv is not None else sys.argv[1:]
    p = argparse.ArgumentParser(description="PAR2860 explorer CLI")
    p.add_argument("--reply-timeout", type=float, default=30.0)
    p.add_argument("--scan-timeout", type=float, default=60.0,
                   help="scan window when auto-selecting the ring (advertises sparsely)")
    p.add_argument("--write-response", action="store_true",
                   help="use write-with-response (default: write-without-response)")
    p.add_argument("--write-uuid", help="override the A00A command (write) characteristic UUID")
    p.add_argument("--notify-uuid", help="override the A00A reply (notify) characteristic UUID")
    sub = p.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("scan"); s.add_argument("--timeout", type=float, default=60.0)
    s.add_argument("--all", action="store_true"); s.set_defaults(fn=cmd_scan)

    s = sub.add_parser("services"); s.add_argument("target", nargs="?")
    s.set_defaults(fn=cmd_services)

    s = sub.add_parser("probe", help="write a payload and report which notify char replies")
    s.add_argument("target", nargs="?")
    s.add_argument("--payload", help="hex bytes to write (default: 5049 = 'PI' ping)")
    s.add_argument("--raw", action="store_true", help="write UNFRAMED (raw bytes, no 0xAB envelope)")
    s.set_defaults(fn=cmd_probe)

    s = sub.add_parser("map", help="sweep every writable char, find the one that reaches the handler")
    s.add_argument("target", nargs="?")
    s.add_argument("--wait", type=float, default=8.0, help="seconds to wait per write char")
    s.add_argument("--payload", help="hex inner payload (default 5049='PI'; try 42='B' reboot)")
    s.add_argument("--raw", action="store_true", help="write payload UNFRAMED (no 0xAB envelope)")
    s.set_defaults(fn=cmd_map)

    # target is optional for ping/peek/dump: omit it to auto-select the lone A00A ring
    s = sub.add_parser("ping"); s.add_argument("target", nargs="?"); s.set_defaults(fn=cmd_ping)

    s = sub.add_parser("peek"); s.add_argument("target", nargs="?")
    s.add_argument("addr", type=_int); s.add_argument("length", type=_int)
    s.set_defaults(fn=cmd_peek)

    s = sub.add_parser("dump"); s.add_argument("target", nargs="?")
    s.add_argument("addr", type=_int); s.add_argument("length", type=_int)
    s.add_argument("outfile")
    s.add_argument("--window", type=_int, default=1024)
    s.add_argument("--retries", type=int, default=3)
    s.set_defaults(fn=cmd_dump)

    args = p.parse_args(argv)
    return asyncio.run(args.fn(args))


if __name__ == "__main__":
    sys.exit(main())
