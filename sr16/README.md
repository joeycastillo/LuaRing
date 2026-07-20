# sr16/ — PAR2860 "Explorer" (exploratory, do not merge to main)

Flash #1 for the PixArt PAR2860 ring: adds PING + PEEK to the stock
`ring_2.5.5.bin` by retargeting one instruction and appending a small
handler. Design: `docs/superpowers/specs/2026-07-20-par2860-explorer-design.md`.
Branch `par2860-explorer`; not merged. No ring is ever written without an
explicit go. `make test` builds and runs host tests. `make patch` produces
`sr16/build/ring_2.5.5_explorer.bin`.

## The explorer CLI (`tools/explorer.py`)

Drives PING/PEEK over the ring's `A00A` command characteristic after flash #1.
Pure logic (framing, reassembly, windowed dump) is in `explorer_cli.py` /
`explorer_dump.py` and unit-tested without a radio; the bleak I/O is in
`explorer_ble.py` (bench-only). Needs bleak (reuse `tools/suota`'s uv env, or
`pip install 'bleak>=0.22'`).

```
python3 tools/explorer.py scan
python3 tools/explorer.py ping <addr>
python3 tools/explorer.py peek <addr> 0x0 64
python3 tools/explorer.py dump <addr> 0x0 0x6000 rom.bin   # dump the 24 KB ROM
```

`dump` reads in windows (default 1 KB; the handler clamps any single PEEK to
4 KB) and retries any short/lossy window — important on the observed-slow link.

