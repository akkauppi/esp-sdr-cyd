# What the readings can and cannot tell you

## Reading the screen

- The trace shows spectral energy from one uncalibrated receiver, sampled in short snapshots. Levels are dB above a noise floor estimated from the current spectrum. There is no calibrated dBm scale.
- The viewer does not decode, classify or identify signals. It cannot measure distance or direction. Several sources can overlap in one column, and a line can come from the board itself. The Wi-Fi and BLE guides only mark nominal channel centres.
- Sampling leaves large gaps. **Coverage** in the header is the share of time inside a frame that was actually sampled. In peak mode only part of that is transformed; the second percentage on the diagnostics page shows it. Neither number is the chance of catching a particular signal. A short burst can fall between snapshots, so no visible peak does not mean nothing is transmitting.
- The widest view is 2400–2480 MHz behind an approximately 67 MHz analogue filter. The edges are less sensitive and are dimmed. A small band at the centre frequency is deliberately suppressed (DC). Retune slightly to look there.
- Levels depend on the hardware AGC, the detector, the estimated floor, how busy the band is, and the board's orientation and surroundings. The same signal can read differently from one moment to the next. Repeat a comparison before trusting it.
- `!` or **Clipping** means at least one sample reached the converter limit. Distortion can begin before that. Don't compare flagged readings.
- Missing data is drawn as hatched rows. It is never filled in.

## Self-generated lines

The board's own clocks can produce narrow lines. Multiples of 40 MHz (2400, 2440, 2480 MHz) are common, and the **40 MHz clock** guide marks them. To check a narrow line, note its frequency, change the centre while keeping the span, and see whether the line stays at the same frequency or moves with the screen. Try battery instead of USB power and a different brightness. Confirm anything important with a second receiver.

## Not yet characterised

| Area | Status |
| --- | --- |
| RF performance | Tuning behaviour and DSP are tested. Sensitivity, analogue bandwidth, antenna response, spur attribution and the board's own emissions need an independent reference receiver. |
| Board variants | Tested on one ESP32-2432S028R (ESP32-D0WD-V3, 4 MiB, CH340, ILI9341-compatible panel, XPT2046 touch). The LCD controller ID is not read back. Other CYD revisions may need the panel settings. |
| Touch latency | Firmware counters stop when the panel transfer completes. Film, optical and backlight delays are not measured. |
| SD cards | The streaming codec and storage worker are tested with simulated hardware. Card compatibility, long recordings, full cards, removal and power loss need testing on real cards. |
| Power and environment | No battery runtime, temperature, moisture or enclosure rating. |

The browser preview keeps at most 12,000 rows in RAM. Download a recording before reloading the page. The device streams directly to the card and has no row limit. The single factory app layout has no rollback partition. Keep a working release or your own flash backup.
