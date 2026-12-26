# ESP32 CYD 2.4 GHz spectrum viewer

A standalone 2.4 GHz spectrum and waterfall viewer for the **ESP32-2432S028R "Cheap Yellow Display"** board. It needs no SDR hardware, no computer and no network. The ESP32's own Wi-Fi receiver is read through [ESP-SDR](https://github.com/ESPARGOS/esp-sdr)'s raw I/Q capture path. The board draws a live trace and a scrolling history on its 2.8" touchscreen.

[![Landscape display with live controls](docs/rf/screen.png)](https://akkauppi.github.io/esp-sdr-cyd/preview/)

**[Try the UI in your browser →](https://akkauppi.github.io/esp-sdr-cyd/preview/)**

It builds on the [CYD display fork](https://github.com/andrewsharmon/esp-sdr-art/tree/displays) and replaces its hidden touch zones with a labelled touch UI:

- **Tap a peak** to freeze the picture and read its frequency and level. **Resume** continues.
- **Scale** sets the top of the plot (20, 40 or 60 dB above the estimated floor). **Level −/+** moves a yellow reference line. It only changes highlighting, never the receiver.
- **Buttons** at the top hides the controls and gives their space to the waterfall. Tapping a peak still works. The same key shows them again, and the choice survives a restart.
- **Menu → Frequency**: centre, span (80 MHz down to 2 MHz), Wi-Fi channel 1/6/11 presets and the full 2400–2480 MHz view.
- **Menu → View options**: peak hold, peak or mean detector, waterfall speed, Wi-Fi or BLE channel guides, day, night or grey palette, and diagnostics.
- **Menu → Recording**: record processed spectrum rows to a FAT MicroSD card and replay them ([RFS1 format](docs/rf/recording.md)).
- **Menu → Settings**: brightness, rotation, panel colour order, mirroring, four-point touch calibration and defaults.
- The **BOOT** button works without touch: short press freezes, a 1 s hold returns to the live view, 3 s changes brightness and 5 s starts touch calibration.

The screen is honest about what it measures. Captures are short snapshots with gaps between them. The header shows the **coverage**, the share of time actually sampled. Missing data is hatched, and possible clipping is flagged with `!`. Levels are in dB relative to an estimated noise floor, from an uncalibrated receiver. No visible peak does not mean nothing is transmitting: short bursts can fall between snapshots. The viewer does not decode or identify signals, and it cannot measure distance or direction. See [limits](docs/rf/limits.md).

## Try it in a browser

Open the [online preview](https://akkauppi.github.io/esp-sdr-cyd/preview/), or open [`preview/index.html`](preview/index.html) directly from disk. It runs the firmware's own UI state machine, renderer and file decoder as WebAssembly. There is no radio in the browser, so the live view shows one fixed synthetic scene, labelled **SIMULATED**. You can record and download a file, or open an `.RFS` file recorded by a device.

## Build and flash

The profile needs an original ESP32 with 4 MiB flash. Read the [hardware guide](docs/rf/hardware.md) and the [Linux build guide](docs/rf/build.md) first. The receiver relies on a private PHY interface, so the ESP-IDF and ESP-DSP revisions are pinned.

```bash
git submodule update --init --recursive components/esp-dsp
scripts/bootstrap.sh          # pinned ESP-IDF and tools under ~/.cache/esp-sdr-cyd
scripts/test.sh               # host C tests (ASan/UBSan) and Python tests
scripts/build.sh rf           # firmware bundle in artifacts/rf
(cd artifacts/rf && sha256sum --check SHA256SUMS)
scripts/board.sh flash /dev/serial/by-id/YOUR-PORT --profile rf   # saves a full backup first
```

| Topic | Guide |
| --- | --- |
| Signal processing, coverage and serial diagnostics | [architecture.md](docs/rf/architecture.md) |
| Board identification, pins, panel and touch set-up | [hardware.md](docs/rf/hardware.md) |
| Build, backup, flash, restore and tests | [build.md](docs/rf/build.md) |
| SD recording format and recovery tool | [recording.md](docs/rf/recording.md) |
| What the readings can and cannot tell you | [limits.md](docs/rf/limits.md) |
| Upstream revisions and the starting code | [lineage.md](docs/rf/lineage.md) |

The firmware does not transmit on purpose: it does not associate, scan, advertise or decode packets. Its own RF emissions have not been independently measured. Over USB it answers only three read-only queries (`VERSION?`, `CYDTOUCH?`, `RF?`).

## Origins and licence

Built on the [display fork by andrewsharmon](https://github.com/andrewsharmon/esp-sdr-art/tree/displays) of [ESPARGOS ESP-SDR](https://github.com/ESPARGOS/esp-sdr). The [browser viewer](https://github.com/ESPARGOS/esp-web-sdr) was studied for signal and display conventions. The [display fork README](README.displays.md) covers the inherited targets and serial interface. Parts of this code were written with AI assistance.

GPL-3.0-or-later ([LICENSE](LICENSE)). Original history, credits and copyright notices are retained. The Fira Sans Condensed bitmap subset keeps its [SIL Open Font License](main/rf/font/OFL.txt). ESP-IDF, ESP-DSP and SDK components keep their own licences.
