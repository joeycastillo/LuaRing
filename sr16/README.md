# sr16/ — PAR2860 "Explorer" (exploratory, do not merge to main)

Flash #1 for the PixArt PAR2860 ring: adds PING + PEEK to the stock
`ring_2.5.5.bin` by retargeting one instruction and appending a small
handler. Design: `docs/superpowers/specs/2026-07-20-par2860-explorer-design.md`.
Branch `par2860-explorer`; not merged. No ring is ever written without an
explicit go. `make test` builds and runs host tests. `make patch` produces
`sr16/build/ring_2.5.5_explorer.bin`.
