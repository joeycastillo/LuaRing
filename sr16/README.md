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
`explorer_ble.py` (bench-only).

**Running it needs bleak, which lives in `tools/suota`'s uv env** — so invoke
through that env (from the repo root). `target` is optional (auto-selects the
lone A00A ring), but passing the address skips the ~minute scan. The dev ring is
`B217DA90-DAE2-16E0-893C-4CED93618F04`:

```
R=B217DA90-DAE2-16E0-893C-4CED93618F04
uv run --project tools/suota python sr16/tools/explorer.py ping $R
uv run --project tools/suota python sr16/tools/explorer.py peek $R 0x10000000 32   # vector table
uv run --project tools/suota python sr16/tools/explorer.py dump $R 0x0 0x6000 rom.bin
uv run --project tools/suota python sr16/tools/explorer.py probe $R               # channel diagnostic
```

Default timeouts are generous (scan 60s, reply 30s) since the ring advertises
sparsely; override with `--scan-timeout` / `--reply-timeout`.

Wire protocol: every write/reply is `[0xAB][0x01][len:u16 BE][crc16:u16 BE][payload]`,
crc16 = CRC-16/ARC (`par2860_frame.py`). Handled transparently by the tool.

## Builds

- `make patch` → `build/ring_2.5.5_explorer.bin` (the explorer).
- `make patch-marker` → `build/ring_2.5.5_explorer_mark.bin` (explorer **+ display
  STEP→TEST**): a BLE-independent proof of OTA delivery — if the ring's step page
  shows `TEST`, the image landed, regardless of whether the command channel answers.

`dump` reads in windows (default 1 KB; the handler clamps any single PEEK to
4 KB) and retries any short/lossy window — important on the observed-slow link.

