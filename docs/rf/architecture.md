# Receiver, rendering and measurement model

This is a receive-only spectrum viewer for the original ESP32. It shows energy relative to the estimated background in the current measurement. It does not decode or identify signals and cannot measure range or direction. A quiet screen does not mean nothing is transmitting.

## Execution

* The normal ESP-SDR paths and the standalone CYD fork remain in the tree. [Lineage and baseline inspection](lineage.md) records the source revisions. `CONFIG_RF_INSTRUMENT` selects the local [board adapter](../../main/targets/esp32/rf_board.c), [panel](../../main/targets/esp32/rf_panel.c) and [card worker](../../main/targets/esp32/rf_storage.c).
* [ESP32 receiver](../../main/targets/esp32/receiver.c) initialises the PHY using Wi-Fi NULL mode, driver configuration in RAM and promiscuous reception. The firmware does not associate, scan for networks, decode packets, start an access point, advertise or implement packet transmission. It does not collect packet callbacks. The original acquisition backend puts the radio in RX. Hardware calibration, local oscillators and electronic interference would require independent RF tests to characterise.
* The fork's low-level snapshot, register protection, filter selection and Q15 FFT code are retained, including [the upstream stuck-ADC fix](https://github.com/ESPARGOS/esp-sdr/commit/0df9857a9d62fe8808b5158f107f29cb51aaf079). The default 2440 MHz tune is prepared before the first capture. A restored or manually changed centre is applied before the next snapshot. No host lease can displace the display. UART accepts only `VERSION?`, `CYDTOUCH?` and `RF?`.
* The 240 MHz part runs the fork's uniprocessor configuration. The main task services UI time, input, card events, one receiver snapshot, LCD and deferred settings. A one-tick delay provides scheduling opportunities. The hardware watchdog configuration includes a five-second task watchdog checking idle on CPU0 with panic enabled. There is no deliberate watchdog disable or artificial feed loop. The system can still hang on a new peripheral or SDK failure.
* Actual input uses XPT2046 PENIRQ, a pressure proxy and median-of-three readings per axis. The first pair of stable contacts must be at least 5.5 ms apart. A latched press needs 35 ms released before it can repeat. The first accepted reading begins an input latency measurement that ends after LCD transfers complete. It excludes time before detection, touch film settling and optical panel response. A confirmed tap is serviced before another capture. A continuous or dirty contact cannot keep the FFT loop waiting indefinitely for stability.
* [State transitions](../../main/rf/ui.c), [hit regions and labels](../../main/rf/controls.c), [rendering](../../main/rf/display.c) and [record format](../../main/rf/codec.c) compile for device, native tests and WebAssembly. Both firmware and browser use identical logical button coordinates. The browser has a local RAM file, simulated hardware and no receiver. It feeds one [synthetic scene](../../main/rf/synthetic.h) that the firmware never includes. Its time and latency cannot validate the ESP32.
* NVS namespace `cydrf` holds one 48-byte little-endian `RFC1` blob with bounded fields and CRC-32. Bytes 17 and 31–34 are reserved and written as zero. The device saves after five seconds without setting changes. The last few seconds of edits can be lost when power fails. A rejected blob selects defaults and an unavailable store leaves the session usable. Failed NVS initialisation does not trigger a partition erase.

## Frequency and time

The [span table](../../main/rf/measurement.c) lists requested sampling and filter settings. All rates are complex I/Q pairs. The analogue response, edge roll-off and crystal error are uncalibrated. A column covers a range, even if its label looks precise. FFT spacing is sample rate divided by FFT length. A Hann window broadens a tone. The numbers below are mathematical spacing and display grouping.

| Display MHz | Centre step MHz | Sample MS/s | Approx. filter MHz | FFT points | Bin spacing kHz | Column width kHz |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 80 | 5 | 80 | 67 | 1024 | 78.125 | 312.5 |
| 60 | 5 | 80 | 62 | 1024 | 78.125 | 234.375 |
| 40 | 2 | 40 | 40 | 1024 | 39.0625 | 156.25 |
| 20 | 1 | 40 | 24 | 2048 | 19.53125 | 78.125 |
| 16 | 1 | 16 | 14 | 1024 | 15.625 | 62.5 |
| 10 | 0.5 | 16 | 12 | 2048 | 7.8125 | 39.0625 |
| 5 | 0.25 | 16 | 12 | 2048 | 7.8125 | 19.53125 |
| 2 | 0.1 | 16 | 12 | 2048 | 7.8125 | 7.8125 |

The default axis is 2400 to 2480 MHz. This does not cover the whole 2.4 GHz allocation uniformly. **Menu → Frequency → Full span** restores the widest view. Dimmed edges outside the nominal filter stay visible but are excluded from floor and peak selection. Centres are limited to 2400–2483.5 MHz. A span may extend beyond these centre limits. Axis labels for the cursor denote the midpoint of the selected column, rounded for readability. A tap snaps to the strongest known column within four display pixels. The selected trace or history freezes until resumed. It cannot resolve separate signals within a column.

A live frame closes after at least 54 ms, following complete snapshots. It includes time spent on the preceding display refresh and scheduling since the last frame boundary. Control changes, SD work, tuning and diagnostic queries can slow acquisition. Captures are discontinuous. During freeze, panel test, calibration and replay no live snapshots are requested. Other menus can continue collecting in the background.

```text
time captured [us] = successful I/Q pairs / configured MS/s
capture coverage [%] = 100 × time captured / frame interval [us]
FFT coverage [%] = 100 × transformed pairs / (configured MS/s × frame interval [us])
```

The first percentage is the displayed **Coverage**. It estimates sample time using the configured clock. RF settling, the analogue bandwidth and the probability of observing a particular event are separate issues. The second percentage is often lower because peak mode transforms selected blocks. A 15,360-pair snapshot at 80 MS/s contains about 192 µs of RF time even if the acquisition operation costs milliseconds. Both percentages relate to the active frame. Deliberate pauses are marked breaks and excluded from subsequent frame intervals. The two percentages are unknown for synthetic data. Coverage is never derived from screen refresh.

## Relative power and integrity

1. [DSP](../../main/rf/dsp.c) checks the source, size, complete FFT blocks and varying I/Q. A preliminary one-in-four sample test falls back to checking all pairs before rejecting a constant stream. The snapshot aperture holds 16,380 usable pairs. It supplies 15 × 1024 or 7 × 2048 pairs. Failed snapshots add no coverage.
2. Peak mode ranks blocks using squared I/Q energy sampled every fourth pair. It transforms the strongest three plus one rotating block if distinct. The maximum power per bin is retained across the frame. Selection favours bursts and can miss weak or short activity. Mean mode transforms every block and averages linear power per bin. Neither detector integrates the gaps.
3. Signed 10-bit I/Q is multiplied by a periodic Hann window and scaled to saturating Q15. The fork's normalised, bit-reversed FFT uses ESP-DSP twiddles. Its DC tracker updates by 1/64 after initialisation. The centre and both adjacent FFT bins are omitted. No interpolation replaces the blind spot. A grouped column may still contain valid neighbouring bins. Frequency order follows the upstream conjugated mapping.
4. The maximum of the included bin codes maps to each of 256 columns. Codes approximate twice the power level in dB using the fork's fixed logarithm, so one step is 0.5 dB. The maximum numeric code is 254. Code 255 means unknown. The gain bytes are raw hardware AGC readbacks over transformed pairs. There is no absolute gain correction, power calibration, antenna correction or dBm conversion.
5. The estimated background is the 20th percentile of known in-band column codes. A first-order filter takes one third of the difference from the previous estimate. A rail hit prevents updating the stored estimate. The main readout is the in-band maximum minus this floor, rounded to the nearest whole dB and limited below to zero. The trace can dip below the zero line. The waterfall stores nonnegative differences in half-dB steps. A moving floor or AGC can change the reading for an unchanged input. Strong broadband activity can raise the estimate.
6. A transformed pair containing −512 or +511 on either axis marks possible clipping. This is conservative and cannot detect every overload. The live reading with `!` is provisional. Peak hold ignores flagged frames. Neither the dB scale nor the yellow reference line changes the receiver.
7. Invalid frames are shown with hatching. Interruptions, frames longer than 162 ms and known recording drops create break rows. Shorter gaps between snapshots remain represented by the coverage estimate. After 250 ms of playback time without a new recorded frame the trace is masked until data returns. No synthetic measurements fill gaps. Slower waterfall settings accumulate per-column maxima over at least 100 or 250 ms. A row is sample history with its own timestamp. **History** uses the actual visible timestamps, so time per pixel can vary.
8. Optional guides indicate nominal centres only. Wi-Fi ticks show channels 1–13 and label 1, 6 and 11. Bluetooth LE shows the three primary advertising centres 2402, 2426 and 2480 MHz. These are [Wi-Fi reference allocations](https://www.cisco.com/c/dam/en/us/td/docs/wireless/controller/technotes/8-5/cisco-enterprise-mobility-design-guide-8-5.pdf#page=134) and [Bluetooth LE reference allocations](https://www.bluetooth.com/wp-content/uploads/2023/03/bluetooth-le-regulatory-aspects-document.pdf#page=17). The clock guide marks multiples of 40 MHz and assigns no cause. The trace turns yellow above the reference line. That is a visual aid, not a bandwidth measurement.

## Memory and transport

Two 320 × 8 RGB565 DMA strips total 10,240 bytes. One scene contains small drawing commands and per-column geometry. The board avoids a 153,600-byte framebuffer. It requests up to 144 history rows of 264 bytes each, halving on insufficient heap or fragmentation while reserving 18,000 bytes. Without history, the current trace and controls remain available. No PSRAM is needed. The FFT uses the [existing shared workspace](lineage.md). The optional card task, 5,632-byte stack and queues are created only after a card request. Its [bounded storage protocol](recording.md) never queues raw samples.

Landscape updates the changing header, trace and waterfall strips. Static controls and frequency labels remain in display RAM between changes. Native portrait rotation 1 can use the controller's 0x33/0x37 scrolling region. Full updates, direction changes and pauses restore from the circular history. Display transport faults trigger a reinitialisation attempt. A timeout cannot detect a disconnected write-only LCD that still accepts SPI transactions.

## Reading diagnostics

**Menu → View options → Diagnostics** has two pages. For unattended measurements use [the local reader](build.md). The serial report is ASCII `RF1 key=integer ... crc=integer` with CRC-32 over the prefix before the separator preceding `crc`. Time values labelled `_us` or `_ms` use the device timer. Use intervals shorter than counter rollover.

| Fields | Meaning |
| --- | --- |
| `lines`, `live`, `shown`, `row_serial`, `series` | Frames ingested, live frames, successful panel updates, history insertions including gaps, resets of the history coordinate system |
| `fps10`, `rows10`, `redraw10`, `fft_s` | Source, waterfall and display rates in tenths per second, then transforms per second over about two seconds |
| `cap_bp`, `fft_bp`, `floor`, `flags` | Coverage in basis points (65535 unknown), floor code and [record flags](recording.md) |
| `heap`, `min_heap`, `largest`, `stack`, `sd_stack` | Internal byte-addressable free heap, its low watermark, largest block, minimum unused main and optional card task stacks in bytes |
| `capture_us`, `process_us`, `render_us`, `ready_ms` | Latest snapshot and FFT-add costs, full render cost including DMA waits, time to first successful panel transfer since the SDK timer started |
| `poll_us`, `response_us`, `max_response_us`, `late_taps` | Maximum input polling interval, last and maximum accepted input-to-transfer delay, count at or above 200 ms |
| `failures`, `lcd_faults`, `sd_errors`, `drops`, `clips`, `rails` | Failed snapshots, LCD faults, card errors, dropped records, flagged live frames and transformed pairs at a converter limit |
| `hidden` | 1 while the on-screen buttons are hidden |
| `long_frames`, `max_interval_us`, `reset` | Live intervals over 100 ms, maximum interval, SDK reset reason |

The full [adapter source](../../main/targets/esp32/rf_board.c) defines the remaining numeric fields. Improving acquisition should be based on these measured quantities and a repeat of the same scenarios. Changing processor topology, the PHY revision or the chip family needs a separate hardware validation.
