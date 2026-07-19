#!/usr/bin/env python3
"""transport.py resolution: the _matches_request identity predicate and the
held-link-first ordering of find_device.

transport.py imports bleak at module top, so this skips under the bare
interpreter `make test` uses; the real run is
`cd tools/suota && uv run python -m pytest ../../tests/tools` (venv has bleak)."""
import asyncio
import os
import sys

os.chdir(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.getcwd(), "tools", "suota"))

try:
    from sr08_suota import transport
except Exception as e:  # no bleak under the bare interpreter -> skip, not fail
    print(f"SKIP suota_transport_test (transport unimportable: {e})")
    sys.exit(0)

m = transport._matches_request

# --- no query: the default SR08 name filter, case-insensitive ---
assert m("ATC_SR08", "uuid-1", None) is True
assert m("atc_sr08", "uuid-1", None) is True
assert m("Some Keyboard", "uuid-1", None) is False
assert m("", "uuid-1", None) is False

# --- name-substring query, case-insensitive ---
assert m("ATC_SR08", "uuid-1", "sr08") is True
assert m("ATC_SR08", "uuid-1", "nope") is False

# --- address/UUID query: exact, case-insensitive; matches even with no name ---
assert m("whatever", "834A-UUID", "834A-UUID") is True
assert m("", "834a-uuid", "834A-UUID") is True
assert m("", "addr", "nomatch") is False
print("OK _matches_request")


async def _ordering():
    saved_retrieve, saved_scan = transport.retrieve_held_device, transport.scan
    try:
        # held link wins: scan is never reached
        calls = []
        held_hit = transport.ScanHit("addr", "ATC_SR08", 0, "held-link", object())
        transport.retrieve_held_device = lambda q, log=None: (calls.append("retrieve"), held_hit)[1]

        async def _scan_boom(timeout, all_devices):
            calls.append("scan")
            return []
        transport.scan = _scan_boom
        hit = await transport.find_device(None)
        assert calls == ["retrieve"], calls
        assert hit.details == "held-link"

        # nothing held: fall back to scan
        calls.clear()
        transport.retrieve_held_device = lambda q, log=None: None

        async def _scan_one(timeout, all_devices):
            calls.append("scan")
            return [transport.ScanHit("a", "ATC_SR08", -40, "adv")]
        transport.scan = _scan_one
        hit = await transport.find_device(None)
        assert calls == ["scan"], calls
        assert hit.name == "ATC_SR08"

        # nothing held, nothing advertising: DeviceError mentions both paths
        transport.scan = lambda timeout, all_devices: _empty()
        try:
            await transport.find_device("SR08")
        except transport.DeviceError as e:
            assert "held link" in str(e), str(e)
        else:
            raise AssertionError("expected DeviceError")
    finally:
        transport.retrieve_held_device, transport.scan = saved_retrieve, saved_scan


async def _empty():
    return []


asyncio.run(_ordering())
print("OK find_device held-link-first ordering")
