# SR08_Ring

A fork of [atc1441/ATC_SR08_Ring](https://github.com/atc1441/ATC_SR08_Ring) aiming to make the ring a platform for deploying lightweight user scripts without constant reflashing.

Original README:

```markdown
# ATC_SR08_Ring Custom firmware demo for the SR08 Smart Ring

Affiliate Link to the Ring:

https://s.click.aliexpress.com/e/_op8fMC1

This repo is made together with this explanation video:(click on it)

[![YoutubeVideo](https://img.youtube.com/vi/xOw-6uMfOjc/0.jpg)](https://www.youtube.com/watch?v=xOw-6uMfOjc)


Use this Android tool to upload the firmware to the Smart BLE Ring:

https://play.google.com/store/apps/details?id=com.dialog.suota&hl=en

Settings as in the OTA_Settings_for_apk.jpg image



The firmware can be compiled with the "SmartSnippets Studio V2.0.20"

The Firmware folder is here: "Firmware_src\projects\target_apps\ble_examples\prox_reporter\Eclipse"

After compiling a custom tool is used to create an OTA Enabled firmware file called "output.bin"
```

## What you can do with this

A sealed AliExpress smart ring becomes a wearable you can reprogram and interrogate entirely over the air:

- **Write Lua, run it on the ring** — a strict Lua subset compiles on your Mac to bytecode for a sandboxed VM and streams over BLE in about a second. A buggy script traps with a red dot, a named error (`div0`, `DEPTH`, `NOMEM`…), and the source line flashing on the display; a runaway loop burns battery but can never take the radio down; a 5-second hold always hands the ring back.
- **A watch face, as a script** — `examples/face.lua` is ~60 lines: time, date, battery voltage, and a text page you push over Bluetooth. Touch cycles pages; a long press turns the display off. It's the demo, not the firmware — the ring at rest is an idle shell showing `rEAdY`, waiting for whatever you write instead.
- **Drive the ring from your Mac** — one command per action: read the display's exact bytes, set the clock, push text, stop and restart the running face, clear the safety breaker.
- **Script it** — the same command files the desktop emulator runs on stdin execute against the physical ring over BLE, and the display output is byte-identical between the two (that's a test that runs, not a slogan).
- **Iterate without fear** — the firmware brings the radio up before anything else, a boot-loop breaker demotes crashing code to a plain flashable ring after three watchdog resets (and heals itself after a quiet minute), and every update travels over the air. The unrecoverable failure mode is designed out, not avoided by care.

## How do you use this

Prerequisites: a Mac with Bluetooth, the [Arm GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads) 13.3 (`arm-none-eabi-gcc`), [uv](https://docs.astral.sh/uv/), and GNU make. For flashing: the ring on its charger near the Mac, and your phone's Bluetooth off (Settings, not Control Center) so it can't grab the ring.

**Desktop emulator — no hardware needed:**

```sh
make            # build the emulator
make test       # the full suite (emulator pipes + tools)
./build/sr08emu # interactive: try  display · text HELLO · set_time 2026 7 17 12 0 0 · touch
```

**Build and flash the firmware:**

```sh
make target                            # cross-build, size-gated (fails the build if it won't fit)
make scan                              # find the ring (scans can take ~30 s; it advertises sparsely)
make flash FLASH_YES=1 RING=ATC_SR08   # build, pack, push over SUOTA, reboot
```

**Talk to the running ring** (the same verbs the emulator answers):

```sh
uv run --project tools/suota sr08 verb display                        # the display, byte for byte
uv run --project tools/suota sr08 verb "text JOEY"                    # your name on a ring
uv run --project tools/suota sr08 verb "set_time 2026 7 17 21 30 0"
uv run --project tools/suota sr08 console                             # interactive REPL
uv run --project tools/suota sr08 run tests/hw/face_smoke.cmds        # scripted checks w/ display asserts
```

**Run real Lua on the ring** (scripts are RAM-resident and volatile: any reboot is a clean slate back to the built-in face; a faulting script lights the red icon and shows `ERR`, a clean exit lights the green icon and hands the ring back):

```sh
uv run --project tools/suota sr08 compile examples/face.lua --disasm    # .lua -> .rbc bytecode, disassembled
uv run --project tools/suota sr08 push examples/face.lua --run          # compile, stage over BLE, run in the VM
uv run --project tools/suota sr08 run tests/hw/script_face_smoke.cmds   # the scripted face, display bytes checked
uv run --project tools/suota sr08 push examples/marquee.lua --run       # "HELLO RING" scrolls across the ring
```

All of these take `--device <name>` if more than one ring is in range, and `alias sr08='uv run --project tools/suota sr08'` shortens the incantation for a bench session.

**Practical safety, learned the hard way:**

- The ring is recoverable **as long as it advertises** — dual-bank SUOTA means a bad flash falls back. Never pass `--ignore-crc-error` after a transfer with missing block ACKs; a corrupt bank plus a reboot is how rings land in factory test mode.
- If the ring ever shows a segment-by-segment "burn-in" pattern (factory test mode): leave it charging until the display goes dark, then push a known-good image — it will complete and boot.
- The flasher locksteps on the receiver's per-block ACKs, logs every block to a timestamped file, and refuses to reboot onto an image the receiver flagged as suspect. `uv run --project tools/suota sr08 push --help` lists the diagnostic knobs.
- Fallback flasher: the Renesas SUOTA app (iOS, or [Android](https://play.google.com/store/apps/details?id=com.dialog.suota&hl=en)) with the settings in `OTA_Settings_for_apk.jpg` — its final "CRC error" on an otherwise-complete transfer is cosmetic.
- `Stock_V160.bin` is the original factory firmware — the recovery image. Keep it.

## Roadmap

The ring is a DA14585: an ARM Cortex-M0 with about 80 KB of usable RAM, a 7-segment LED display bit-banged from 13 GPIOs, a touch pad, 1 MB of SPI flash, and a 16 mAh battery.

The catch is that iterating on that code means rebuilding firmware and reflashing a sealed object with no debugger, which dies if you open it. So the goal here isn't a better demo. It's to only ever have to flash it **once**.

The premise:

- A **supervisor** in C that always runs and always keeps Bluetooth alive, so the ring can always be recovered.
- **User scripts** as guests on top of it, compiled to bytecode for a VM (not actual ARM assembly) and pushed over Bluetooth. A bad script can terminate with a runtime error, but it won't take the ring down with it.
- A **desktop emulator**, so most of the work happens somewhere that has a debugger, and only finished code meets hardware.

**Status: the supervisor, the BLE console, the script VM, and the idle shell are real and running on hardware.** Display parity with the emulator landed 2026-07-17; scripting landed the same day — real Lua compiled on the Mac, pushed over BLE, sandboxed on the ring, with a scrolling marquee too dangerous for the C supervisor running safely as a guest. The built-in C watch face has since been deleted on purpose: the ring is a platform now, and the watch face is just a script you push. Faults report a named error and the source line on the display. A pushed script survives sleep and charging (the chip's RAM is retained); a full discharge or reflash boots back to `rEAdY`, one second from re-push. Persistence-to-flash is deliberately out of scope — the flash holds the firmware and its recovery path, and this project's first rule is that the ring always comes back. Next up: letting scripts talk to the ring's sensors (accelerometer, heart-rate) and the radio.
