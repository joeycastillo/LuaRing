# SR08_Ring

A fork of [atc1441/ATC_SR08_Ring](https://github.com/atc1441/ATC_SR08_Ring) that turns a sealed $20 AliExpress smart ring into a programmable wearable: a **supervisor firmware** you flash once, plus **user scripts** in a Lua subset that compile on your Mac, stream over Bluetooth in about a second, and run sandboxed on the ring. No debugger, no disassembly, no reflashing to iterate — and as of the BLE arc, the ring is also a **Bluetooth keyboard**: it types, clicks through Keynote, and works your Mac's media keys, over an encrypted link, from a script you wrote.

## What you can do with this

- **Write Lua, run it on the ring** — a strict Lua subset compiles to bytecode for a sandboxed VM and pushes over BLE. A buggy script traps with a red dot, a named error (`div0`, `DEPTH`, `NOMEM`…), and the source line on the display; a runaway loop burns battery but can never take the radio down; a 5-second press always hands the ring back.
- **Make it a keyboard** — `hid(0, mod, key)` sends keystrokes, `hid(1, lo, hi)` sends consumer keys (play/pause, volume). `examples/clicker.lua` is a presentation clicker in 25 lines: tap = next slide, long press = previous. While a HID script runs the ring is a keyboard; the moment it stops, the ring drops the host and goes back to being a console. Scripts get exactly one keyboard verb and one readiness query — pairing, bonds, and trust never touch script code.
- **Everything is encrypted** — the ring at rest shows `rEAdY` and refuses unencrypted access to anything: console, script push, firmware flash, keyboard. You pair once from your OS's Bluetooth settings (the ring displays a 6-digit passkey), and every tool rides that bond silently. No bond, no bytes.
- **Drive the ring from your Mac** — one command per action: read the display's exact bytes, set the clock, push text, poke the I2C sensors, stop and restart the running script. The same command files the desktop emulator runs on stdin execute against the physical ring, and the display output is byte-identical between the two (that's a test that runs, not a slogan).
- **Iterate without fear** — the radio comes up before anything else, every update travels over the air, and a ladder of recovery modes (a deliberate service mode, a boot-loop breaker, dual-bank fallback) is designed so the one unrecoverable failure — a ring that can't be flashed — can't happen.

## The shape of it

The ring is a DA14585 (Cortex-M0, ~80 KB usable RAM, no debugger once sealed) driving a 6×7 LED matrix, one touch pad, an accelerometer, and a heart-rate sensor, with 1 MB of SPI flash and a 16 mAh battery. **Never open one — opening it destroys it.** BLE is the only way in, which is the whole design constraint:

- The **supervisor** (C) owns the radio, the touch pad, and the display policy. It always runs, always keeps BLE alive, and always hears the 5-second abort press — even under a wedged script.
- **Scripts** are guests: bytecode in RAM, mediated syscalls, no pointers, no registers. They can spend the battery (that's the author's call); they cannot touch the radio or the flash. Scripts are deliberately volatile — any reboot is a clean slate back to `rEAdY`. No script, no code runs.
- The **emulator** (`make && ./build/sr08emu`) is the same supervisor and VM compiled for your Mac, answering the same verbs on stdin. Most development never touches hardware.

## Getting started

Prerequisites: a Mac with Bluetooth, the [Arm GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads) 13.3 (`arm-none-eabi-gcc`), [uv](https://docs.astral.sh/uv/), and GNU make. For any flashing: ring on its charger near the Mac, phone Bluetooth off (from Settings, not Control Center) so the phone can't grab it.

**No hardware needed:**

```sh
make            # build the emulator
make test       # the full suite (emulator pipes + tools)
./build/sr08emu # interactive: try  display · text HELLO · set_time 2026 7 19 12 0 0 · touch
```

**First flash** (from stock or ATC firmware, both of which accept plain unencrypted SUOTA):

```sh
make target                          # cross-build, size-gated (fails the build if it won't fit)
make scan                            # find the ring; scans take ~30 s (sparse advertiser)
make flash FLASH_YES=1 RING=<name>   # the advertised name from the scan (stock: SR08)
```

The ring reboots to `rEAdY` — locked, advertising, waiting to be paired.

An `alias sr08='uv run --project tools/suota sr08'` shortens every command below; the long form works everywhere.

## Pairing (do this once per host)

Everything on a normal boot requires an encrypted link, so the first move is a bond:

1. On the ring: **long-press** the touch pad. That opens the carousel — **tap advances** through the pages (`run ?` → `PAIr?` → `boot?` → `SAFE?`; on a fresh ring with no script staged it opens on `PAIr?` directly), **long-press commits** the page you're on. Commit `PAIr?`.
2. The display shows `PAIr` and the ring accepts pairing for ~60 seconds. Pair from **System Settings → Bluetooth** (macOS) or Settings → Bluetooth (iOS) — not from a random BLE app.
3. The ring displays the 6-digit passkey as two halves of three digits, alternating once a second: **first half left-aligned, second half right-aligned**. Type all six into the OS dialog. The ring shows `done`.

That's it. From now on every `sr08` command rides the bond silently — macOS holds the ring, and the CLI finds the held link without even scanning. The bond also makes the ring attachable as a real keyboard (Apple platforms refuse HID input from unencrypted devices — this is why everything is gated).

**The bond lives in RAM, on purpose.** Rebooting the ring (the `boot?` carousel page, or a firmware flash) erases it, and no OS recovers from that on its own: your Mac or iPhone will just fail to connect, and the CLI will tell you exactly what happened and what to do — **Forget the ring in Bluetooth settings, then re-pair via `PAIr?`**. One Settings visit, one passkey. (Ignore any stale name or "Keyboard" label your OS caches for the ring between identities; trust the address, not the label.)

## Talk to the ring

The same verbs the emulator answers, over the encrypted link:

```sh
sr08 verb display                        # the display, byte for byte
sr08 verb "text JOEY"                    # your name on a ring
sr08 verb "set_time 2026 7 19 21 30 0"
sr08 console                             # interactive REPL
sr08 run tests/hw/script_face_smoke.cmds # scripted checks with display asserts
```

All commands take `--device <name>` if more than one ring is in range, and `--timeout 30` helps when the ring is advertising (it advertises sparsely).

## Run scripts

```sh
sr08 compile examples/face.lua --disasm  # .lua -> .rbc bytecode, disassembled
sr08 push examples/face.lua --run        # compile, stage over BLE, run in the VM
sr08 push examples/marquee.lua --run     # "HELLO RING" scrolls across the ring
sr08 verb stop                           # stop the guest; the shell takes the ring back
```

What's in `examples/`:

| Script | What it does |
|---|---|
| `face.lua` | A watch face: time, date, battery, and a text page you push over BLE. Tap cycles pages. |
| `marquee.lua` | Scrolling text — too display-hungry for firmware, perfectly safe as a guest. |
| `accel.lua` | Live accelerometer axes over raw I2C — a sensor driver in Lua. |
| `clicker.lua` | Presentation clicker: tap = next slide, long press = previous. |
| `typetest.lua` | Tap types the letter `a` — the minimal HID delivery proof. |
| `media.lua` | Tap = play/pause via consumer keys. |
| `notif.lua` | Marquees pushed text like a notification; tap dismisses. |

A clean exit lights the green icon and hands the ring back to the shell; a fault lights the red icon and puts the trap name and source line on the display (details on the console via `sr08 verb status`). A script survives sleep and charging; a reboot or full discharge boots back to `rEAdY`, one second from re-push. And always: **hold the touch pad ~5 seconds to abort any script** — the supervisor never stops listening.

### HID scripts in particular

Call `ble()` once at startup to present the keyboard; call `hid(slot, a, b)` to send. Slot 0 is the keyboard (`a` = modifier bits, `b` = HID usage ID — `hid(0, 0, 0x04)` types `a`, then `hid(0, 0, 0)` releases); slot 1 is consumer control (`hid(1, 0xCD, 0x00)` is play/pause). `hid()` returns `false` when the host isn't ready — check it, don't assume. When the script exits (or you abort), the ring releases all keys, drops the host, and reverts to its console identity; the bond survives, and the host re-attaches next time a HID script runs.

## Writing scripts

A strict subset of Lua: integers (no floats — division is `//`), strings with `..` concatenation, `local` variables and functions, `if`/`while`, `and`/`or`/`not`. The compiler rejects everything outside the subset with a line number, and out-of-range literal arguments fail at compile time rather than on the ring.

The builtins are the entire world a script gets:

| | |
|---|---|
| Display | `show(s)` (≤5 chars), `power(on)` |
| Time | `hour() minute() second() year() month() day()`, `millis()` |
| Sleep | `sleep(ms)`, `sleep(FOREVER)` — events wake early |
| Input | `poll_gesture()` → `NONE` / `TAP` / `LONG_TAP` |
| Pushed text | `text_ready()`, `get_text()` |
| Battery | `battery()` → millivolts |
| Strings | `len(s)`, `sub(s, i, j)` |
| I2C | `i2c_read(addr, reg)` → 0–255 or −1, `i2c_write(addr, reg, val)` → bool, `p30()` |
| BLE HID | `hid(slot, a, b)` → bool, `ble()` → 0–3 readiness, `ble_event()` |

Bus and radio conditions are values (−1, `false`), never traps — a Lua I2C bus scanner is a supported use. The examples are the best reference; `tools/suota/sr08_suota/lang/check.py` is the authoritative subset boundary.

## When things go wrong

The recovery ladder, in the order to try it:

1. **A known-good push.** Bonded: `make flash` just works. Unbonded: pair first (`PAIr?`), or —
2. **`SAFE?` on the carousel.** One boot of service mode: unencrypted full surface, no keyboard profile, display says `SAFE`. Anything can flash it plainly — the CLI, or the Renesas SUOTA app on a phone ([Android](https://play.google.com/store/apps/details?id=com.dialog.suota&hl=en)/iOS, settings in `OTA_Settings_for_apk.jpg`) — no Mac required. The mode never survives a second boot or a power loss. `sr08 push <image> --open` arms it before flashing so a bench session can chain flashes without touching the ring.
3. **The breaker.** Three watchdog resets inside a minute and the ring demotes itself to a dark, unencrypted, SUOTA-only advertiser — crashing firmware can't lock you out. It heals itself after a quiet minute.
4. **Dual-bank SUOTA.** A bad transfer falls back to the previous image. Never force past a CRC error the receiver flagged; the flasher refuses to reboot onto a suspect image for a reason.
5. **Factory test mode** (segment-by-segment burn-in pattern): leave it charging until the display goes dark, then push a known-good image. `Stock_V160.bin` in this repo is the original factory firmware — the recovery image of last resort. Keep it.

The one rule under all of this: the ring is recoverable **as long as it advertises**. Every mode on the ladder keeps SUOTA reachable; that property is the project's first law, and changes that would break it don't ship.

## Layout

```
src/api/         guest <-> supervisor contract (the script API)
src/hal/         supervisor <-> hardware contract (header only)
src/supervisor/  the platform: shell, pairing, HID, I2C, status — portable C
src/vm/          the bytecode VM
src/emulator/    the Mac host + simulated HAL
src/target/      the DA14585 firmware host + ring HAL
tools/suota/     the sr08 CLI: scan/verb/console/compile/push/run + flasher
examples/        the Lua guests
tests/           emulator pipe tests; tests/hw/ runs against the real ring
Firmware_src/    Renesas SDK6, vendored, unmodified
```

Credit where due: [ATC1441](https://github.com/atc1441/ATC_SR08_Ring) cracked this ring open (figuratively — see rule one) and published the pinout, the display decoding, and the original custom firmware this fork grew from. His [teardown video](https://www.youtube.com/watch?v=xOw-6uMfOjc) is the right orientation to the hardware.
