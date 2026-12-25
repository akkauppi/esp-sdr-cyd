# What the starting code does

Inspection on 25 December 2026 used these fixed revisions. All file references in
this section describe the starting points, before the viewer changes.

| Source | Files examined and consequence |
| --- | --- |
| [ESP-SDR 3ab3b65](https://github.com/ESPARGOS/esp-sdr/tree/3ab3b65bb62f2d9427ee33c2c3b627427e729294) | `main/targets/esp32/receiver.c`, memory guard, `main/common/{rx_*,spectrum*,burst_*}`, tests and [capture notes](https://github.com/ESPARGOS/esp-sdr/blob/3ab3b65/docs/how-it-works.md). Original ESP32 uses checked snapshots and a fixed memory aperture. |
| [Display fork 2d32152](https://github.com/andrewsharmon/esp-sdr-art/tree/2d32152ace0494c285021eae7209664ee71fba68) | Actual Git base. [Board notes](https://github.com/andrewsharmon/esp-sdr-art/blob/2d32152ace0494c285021eae7209664ee71fba68/docs/displays.md), `main/targets/esp32/{cyd_ui,receiver}.c`, Kconfig, CMake, defaults, CI and scripts. Fork base on the upstream line is f86da81807b7f6e850742f6b789d9468c190ad41. |
| [Browser 6995ed7](https://github.com/ESPARGOS/esp-web-sdr/tree/6995ed78915a034be54be68abf986d608d7624c4) | `app.js` functions `specToDbfs`, `specLoop`, `renderSpec`, axis, auto-scale, hold and waterfall. `radio.js` and test fixtures use capture metadata. Follow the same conjugated frequency ordering and separate coverage from refresh. Use a relative vertical reference here. |
| [ESP-IDF 25fe69f](https://github.com/espressif/esp-idf/tree/25fe69f946311abdaf9ad56591f25fedbc20ac98) | `firmware-targets.json` ESP32 profile, IDF 6.2.0 development snapshot, Xtensa GCC 16.1.0 esp-16.1.0_20260609. Private PHY symbols and registers depend on this revision. |
| [ESP-DSP a53a075](https://github.com/espressif/esp-dsp/tree/a53a0756833c045311ea1d79a2badf495cdfde4c) | Git submodule. FFT twiddles come from `dsps_fft2r_init_sc16`. Component manager disabled for this build. |

## Baseline data path

1. ESP-IDF minimal build selects UART0, SPI LCD, NVS, PHY, Wi-Fi, timers, GPIO
   and ESP-DSP. The 240 MHz ESP32 profile runs FreeRTOS on one core, 1 kHz tick,
   8192-byte main stack. No PSRAM. Final Kconfig selects DIO at 40 MHz, 4 MiB,
   a standard 1 MiB factory app at 0x10000, NVS at 0x9000 and phy_init at
   0xf000. The repository's custom `partitions.csv` is **inactive**.
2. The receiver uses Wi-Fi NULL mode, promiscuous reception, PBUS TX off,
   RX on and hardware AGC. It captures no packets in the display path.
   The library's startup calibration and oscillator leakage need an independent
   receiver to characterise. No promise of zero emissions follows from source review.
3. Two SRAM banks, 0x3ffe8000 through 0x3fff7fff inclusive, are reserved
   outside heap and guarded at link time. Capture fills them with a sentinel,
   applies an analogue filter, changes SRAM ownership, triggers a bounded
   dump, restores registers and checks the word count and sentinels. The
   20 ms timeout is a fault limit. It does not describe the RF time observed.
4. The fork moves execution to `cyd_step` between serial polls, with a tick
   of sleep per idle pass. Host setup commands acquire a five-second lease
   and can reuse the same FFT workspace. `CYD?` itself pauses this baseline.
   A measurement script must issue `RELEASE` and account for that perturbation.
5. The common workspace includes 8192 bytes of complex FFT data, 4096 for
   the Hann window, 8192 for max or mean, 4096 for twiddles and 2080 for a
   serial frame. CYD adds 48,960 bytes for its 204 × 240 waterfall in portrait
   plus two 4800-byte DMA strips, palette and state. A full 16-bit screen
   alone would require 153,600 bytes. These counts exclude SDK overhead.
6. Capacity is 16,380 usable sample pairs. The actual snapshot is an integer
   number of FFT blocks, 15 × 1024 or 7 × 2048. In peak mode the fork ranks
   blocks by every fourth sample, transforms the top three plus a rotating
   block when distinct and selects the strongest bin per column. In mean
   mode it transforms all blocks and averages linear power. It smooths a
   20th-percentile floor, hides three DC bins and targets 40 ms per line.
   The [reported 23 lines/s](https://github.com/andrewsharmon/esp-sdr-art/commit/215e009)
   concerns the fork author's setup.
7. LCD on SPI2 at 40 MHz uses RGB565 in strips with DMA completion callbacks.
   Portrait can use VSCRDEF (0x33) and VSCSAD (0x37) for one waterfall row per
   update when MV and MY are both clear. A rotated row axis requires a redraw.
   The fork only reads one screen coordinate from the XPT2046 on SPI3.
   That consumes the general-purpose host otherwise needed for the SD socket.
8. The fork sets its initial displayed centre to 2437 after preparing 2412.
   Its fast path can skip the first retune when calibration is still fresh.
   Also, upstream [0df9857](https://github.com/ESPARGOS/esp-sdr/commit/0df9857a9d62fe8808b5158f107f29cb51aaf079)
   postdates the fork and addresses inactive ADC samples. Both matter when
   interpreting a baseline. No signal identity follows from a spectral shape.

## Licensing

The original history, [license](../../LICENSE), [display implementation](../../main/targets/esp32/cyd_ui.c)
and contributor credits are retained. The viewer firmware and the shared
preview code are GPL-3.0-or-later. ESP-DSP, ESP-IDF, bundled SDK binaries and
other third-party components keep their own terms. Distribute the matching
source, build scripts and dependency revisions with any published firmware.
The original board backup is private and is never part of a release.
