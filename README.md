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

## Roadmap

The ring is a DA14585: an ARM Cortex-M0 with about 80 KB of usable RAM, a 7-segment LED display bit-banged from 13 GPIOs, a touch pad, 1 MB of SPI flash, and a 16 mAh battery.

The catch is that iterating on that code means rebuilding firmware and reflashing a sealed object with no debugger, which dies if you open it. So the goal here isn't a better demo. It's to only ever have to flash it **once**.

The premise:

- A **supervisor** in C that always runs and always keeps Bluetooth alive, so the ring can always be recovered.
- **User scripts** as guests on top of it, compiled to bytecode for a VM (not actual ARM assembly) and pushed over Bluetooth. A bad script can terminate with a runtime error, but it won't take the ring down with it.
- A **desktop emulator**, so most of the work happens somewhere that has a debugger, and only finished code meets hardware.

First milestone, the big TODO: a watch face showing the time, the date, the battery and an arbitrary string.

**Status: design stage. No new code yet.**

## Flashing

Firmware goes to the ring over the air (SUOTA) — a sealed ring has no wired path in. This repo ships its own command-line flasher, the `sr08` CLI in `tools/suota/` (Python + [bleak](https://github.com/hbldh/bleak), managed by [uv](https://docs.astral.sh/uv/)):

```sh
make flash    # build the target firmware, pack it, push it to the ring
make scan     # find the ring (and anything else advertising nearby)
```

The CLI paces itself against the receiver — the stock firmware acknowledges every 240-byte block, and the flasher locksteps on those ACKs — logs every block and status notification to a timestamped file, and refuses to reboot the ring onto an image the receiver flagged as suspect. `uv run --project tools/suota sr08 push --help` lists the diagnostic knobs (pacing, block size, retries, bank selection).

Fallback: the Renesas SUOTA app (iOS, or [Android](https://play.google.com/store/apps/details?id=com.dialog.suota&hl=en)) with the settings shown in `OTA_Settings_for_apk.jpg` — its final "CRC error" on an otherwise-complete transfer is cosmetic. Keep the phone next to the ring for the whole transfer.

`Stock_V160.bin` is the original factory firmware — the recovery image.
