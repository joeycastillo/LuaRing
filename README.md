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

Unchanged from upstream. Uses the Renesas [SUOTA app](https://play.google.com/store/apps/details?id=com.dialog.suota&hl=en) with the settings shown in `OTA_Settings_for_apk.jpg`.

`Stock_V160.bin` is the original factory firmware.
