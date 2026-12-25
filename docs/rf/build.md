# Linux build, backup and recovery

Use a normal user account and a clean Git checkout including the ESP-DSP submodule. The viewer is standalone once flashed. Network access is needed for the initial tool downloads only. The offline [preview](../../preview/index.html) is already built.

## Reproduce the ESP32 environment

Test host family is Ubuntu 24.04 x86-64, Python 3.12 and Bash. Install the distribution packages `git`, `ca-certificates`, `python3`, `python3-venv`, `python3-pip`, `build-essential`, `bison`, `flex`, `gperf`, `m4`, `libffi-dev`, `libssl-dev`, `libusb-1.0-0`, `dfu-util`, `wget`, `unzip` and `xz-utils` if missing. The first install downloads the SDK, submodules, Xtensa tools and wheels. Reserve several GiB of free space.

```bash
git submodule update --init --recursive components/esp-dsp
scripts/bootstrap.sh
scripts/build.sh rf
(cd artifacts/rf && sha256sum --check SHA256SUMS)
```

[versions.sh](../../scripts/versions.sh) pins the [display fork](https://github.com/andrewsharmon/esp-sdr-art/tree/2d32152ace0494c285021eae7209664ee71fba68), [ESP-IDF](https://github.com/espressif/esp-idf/tree/25fe69f946311abdaf9ad56591f25fedbc20ac98) and [ESP-DSP](https://github.com/espressif/esp-dsp/tree/a53a0756833c045311ea1d79a2badf495cdfde4c). Use IDF's matching Xtensa tools. The SDK is a 6.2 development snapshot. The receiver relies on a private PHY interface. A random release of IDF can build a different or unusable receiver. Host CMake 3.31.6, Ninja 1.11.1.4 and the [IDF Python constraints](../../scripts/idf-python.lock) are recorded separately.

By default the host tools are under `$HOME/.cache/esp-sdr-cyd` or `$XDG_CACHE_HOME/esp-sdr-cyd`. Override with `RF_CACHE`, `RF_IDF_PATH` or `RF_TOOLS_PATH` before bootstrap. No shell startup changes are needed. Start a fresh shell if another SDK is active. For manual IDF work run `source scripts/environment.sh` from the repository root.

Optionally, `scripts/build.sh baseline` builds the unmodified display fork in a separate clean checkout for comparison. The `rf` profile uses `sdkconfig.defaults`, `sdkconfig.defaults.cyd`, `sdkconfig.defaults.rf` and the target defaults. It configures a large single factory app and reproducible-build mode. The version record uses the commit time unless `SOURCE_DATE_EPOCH` is set. Changing the Git revision, source files, config, SDK or timestamp can change the binary. Build the exact revision in the manifest in a clean checkout when comparing hashes. The local `build-rf/sdkconfig` persists menu edits until defaults change. Use a fresh build directory to remove such edits.

## Connect, save and verify

Read [hardware identification](hardware.md) first. Close serial monitors. Use a stable data cable and power source. Give your account normal distribution-specific serial access. Verify which device appears when you connect the board. The command below uses one example CH340 path. Never select a port by guesswork.

```bash
ls -l /dev/serial/by-id/
PORT=/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0
scripts/board.sh identify "$PORT"
scripts/board.sh backup "$PORT" --baud 460800
```

Each operation enters the bootloader, checks the original ESP32, secure boot, flash encryption and 4 MiB size, and resets the device on completion. If auto-reset fails, hold BOOT, briefly press EN and release BOOT once the bootloader connects. Reduce the baud rate to 115200 if required.

The backup command creates a new private directory under `~/.local/share/esp-sdr-cyd/backups/` with a UTC timestamp, reads all 4,194,304 bytes, compares them with the chip and writes a SHA-256 sidecar. Keep the matching pair private. Factory images can contain unique credentials and calibration data. A backup from another board is unsuitable. Use the actual path printed by backup in place of the example below.

```bash
BACKUP="$HOME/.local/share/esp-sdr-cyd/backups/YYYYMMDDTHHMMSSZ/flash.bin"
scripts/board.sh verify "$PORT" --backup "$BACKUP" --baud 460800
scripts/board.sh flash "$PORT" --profile rf --backup "$BACKUP" --baud 460800
```

`verify` compares the complete device with the specified backup. Run it before replacement or immediately after a restore. Starting an application may itself change NVS. On a stock device, omitting `--backup` from `flash` first saves a verified backup. Supplying an existing backup validates its file and sidecar, then skips a new read. No full-chip erase or eFuse change is requested. The script uses the [esptool read and write operations](https://docs.espressif.com/projects/esptool/en/latest/esp32/esptool/basic-commands.html) and [verify-flash](https://docs.espressif.com/projects/esptool/en/latest/esp32/esptool/advanced-commands.html). A failed write or loss of power can require reflashing via the ROM loader.

| Offset | File under `artifacts/rf/` | Purpose |
| --- | --- | --- |
| 0x1000 | bootloader.bin | ESP32 second-stage bootloader |
| 0x8000 | partition-table.bin | NVS, PHY and factory app layout |
| 0x10000 | esp_sdr.bin | Spectrum viewer application |

Use all three files from the same manifest. A normal update preserves the NVS area on this layout. A previous firmware with different partitions may be damaged by the change. To replace the entire device image with the saved one, including application data and settings, run the following deliberately.

```bash
scripts/board.sh restore "$PORT" --backup "$BACKUP" --baud 460800
```

## Test without flashing

```bash
scripts/test.sh
```

The first command runs ASan/UBSan C tests, the real storage worker with simulated hardware and the inherited plus project-specific Python tests. `--core` omits Python. `SANITIZE=0` is an explicit fallback for a compiler without the sanitizers. The host stress test replays 38,400 reproducible UI events with corrupt settings loads, short or missing history and timer rollover. It checks state invariants, one action per contact and strip rendering. None of this can test the physical touch film, driver or display.

To regenerate the standalone preview, install `clang-18 lld-18 wasi-libc libclang-rt-18-dev-wasm32` and run `scripts/preview.sh`. Use `WASI_ROOT`, `CLANG` or `WASM_LD` for alternative install paths. Open `preview/index.html` directly. No local server or remote fonts are used. The C renderer and UI state machine run as embedded WebAssembly. The prebuilt font lives under `main/rf/font/`.

The optional offline browser test uses Node and Playwright Core. Set `CHROMIUM` to an installed matching executable, or install Playwright's browser in the cache. Use a temporary directory for Node dependencies.

```bash
WEBTOOLS="$(mktemp -d)"
npm install --prefix "$WEBTOOLS" playwright-core@1.66.1
"$WEBTOOLS/node_modules/.bin/playwright-core" install chromium --only-shell
NODE_PATH="$WEBTOOLS/node_modules" node scripts/test-browser.cjs
```

## Measure a running unit

```bash
source scripts/environment.sh
python scripts/measure.py "$PORT" --seconds 60 --interval 5 --summary report.json > run.jsonl
python scripts/measure.py "$PORT" --seconds 3600 --interval 60 --strict-live --summary hour.json > hour.jsonl
```

Opening a serial port can reset a CH340 board. On Linux, the reader uses a raw file descriptor and does not change DTR or RTS explicitly. This avoided a reset on the tested board. Other USB bridges, terminals or drivers may behave differently. The optional `--reset` deliberately pulses EN once at the beginning. On RF firmware the subsequent 1 Mbaud `RF?` requests are passive and checksum protected. Strict monitoring expects uninterrupted default live operation. A deliberate freeze or menu visit can fail that test. Use `--baseline` **only** on the unmodified fork, whose 2 Mbaud query and release can interrupt acquisition and wipe the visible history.
