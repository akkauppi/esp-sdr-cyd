# RFS1 recording and playback

The receiver records processed spectrum rows only. A record contains no MAC address, packet, device label, absolute time, location, user-entered name, fingerprint or raw I/Q. A series of measurements can still say something about when and where it was recorded, so share files with that in mind.

## Storage behaviour

- Use a compatible FAT-formatted MicroSD card. The firmware does not partition or format media. Do not rely on exFAT support. Insert and remove cards with the board powered down. Stop recording before removing power.
- Choose **Menu → Recording → Record SD** in the live view. SD is mounted only when requested. An error is reported if there is no usable card. Capture remains available. The project never silently substitutes synthetic data for failed live measurements.
- The worker considers only numbered, short names in the root, from `RF0001.RFS` through `RF9999.RFS`. It selects the next number above the largest, uses exclusive creation, never deletes old files, and reports an error at the limit. **Play SD** selects the highest number. **Previous** and **Next** wrap through the files present. **Rewind** restarts the selected file. **Live** returns to the live view. Rotation and display changes do not change the stored grid.
- A file starts at the first stored row. Freezing the live view creates a time discontinuity. The next valid row carries a break flag. Changing the span, centre or detector changes the frame metadata and begins a fresh display history on replay. The recorded row interval includes capture, processing, intervening rendering and scheduling delays for that acquisition period.
- A queue holds up to six processed frames. An extra request slot is reserved for control messages. A blocked card never stalls capture waiting for space. The next enqueued frame reports the number lost, saturating at 65535. If no later row is stored, the final loss count is visible only in diagnostics.
- The writer calls `fsync` every 16 complete records and on close. A short write or a failed sync or close stops that file. Abrupt power loss can lose buffered rows or damage FAT metadata. File CRCs cannot repair a filesystem. Keep an unmodified copy for recovery. On a PC, validate consecutive records from the start, preserving only a verified prefix in a new file.
- The reader validates size, CRC, supported settings, elapsed-time order, source consistency and selected field invariants. It stops on a bad record and displays a card error. It never pads a missing interval with zero energy. At normal end of file the view freezes until you rewind or leave replay. A read worker may have up to six rows prefetched when a card is removed.
- The offline preview has a single in-memory file slot, capped at 12,000 rows (3,648,000 bytes). Recording again replaces that copy. Browser reload loses the slot. Import validates the complete file before switching. Exported simulation rows retain their synthetic flag. The device streams directly from media and has no 12,000-row restriction.

At 18 frames/s the data rate is 5,472 bytes/s, about 19.7 MB per hour or 157.6 MB per eight hours before filesystem overhead. This is a calculation, not measured card throughput. The waterfall speed control decimates display rows only.

## Binary layout

A file consists entirely of consecutive 304-byte records. The version marker is repeated in every record. All multibyte integers are unsigned little-endian. There is no structure padding. The first timestamp must be zero, later timestamps strictly increase, and all must be at most 2,147,483,647 ms. Use the [codec](../../main/rf/codec.c) and [stream checks](../../main/rf/stream.h) as the reference implementation.

| Byte offset | Bytes | Meaning |
| --- | ---: | --- |
| 0 | 4 | ASCII `RFS1` |
| 4 | 4 | Milliseconds since first stored frame |
| 8 | 4 | Centre frequency, kHz |
| 12 | 4 | Acquisition interval, µs |
| 16 | 4 | Valid captured complex pairs |
| 20 | 4 | Pairs transformed by FFTs |
| 24 | 2 | FFT length, 1024 or 2048 |
| 26 | 1 | Display span, MHz |
| 27 | 1 | Sample clock, MS/s |
| 28 | 1 | Requested approximate analogue bandwidth, MHz |
| 29 | 1 | Estimated noise floor in half-dB codes, 255 if missing |
| 30 | 1 | Flags below |
| 31 | 1 | Reserved marker, 0–2. Written as 0 and ignored on replay. |
| 32 | 2 | Captured coverage, basis points, 65535 unknown |
| 34 | 2 | Analysed coverage, basis points, 65535 unknown |
| 36 | 1 | Minimum receiver gain index in transformed samples, 255 unknown |
| 37 | 1 | Maximum receiver gain index in transformed samples, 255 unknown |
| 38 | 2 | Failed acquisition count during interval |
| 40 | 2 | Rows dropped before this record |
| 42 | 2 | Column count, always 256 |
| 44 | 256 | Power codes from low to high frequency, 0–254. 255 denotes no measurement. |
| 300 | 4 | CRC-32/ISO-HDLC over bytes 0–299, same result as Python `zlib.crc32` |

| Flag mask | Meaning |
| --- | --- |
| 0x01 | At least one measured column and a valid floor |
| 0x02 | Sample at a converter limit, possible clipping. Retain the shape with a warning and exclude it from peak hold. |
| 0x04 | One or more acquisition failures during the interval |
| 0x08 | Simulated data. Both coverage fields are unknown and both pair counts are zero. |
| 0x10 | Within-frame linear-power mean. Otherwise the detector is peak. |
| 0x20 | Hardware automatic gain control |
| 0x40 | Discontinuity before this frame |
| 0x80 | Reserved, rejected in version 1 |

Use `(code - floor) / 2` for relative dB when both are available. The history clamps negative differences at its lowest colour. For display column i, the nominal centre in kHz is `centre - 500 * span + (i + 0.5) * 1000 * span / 256`. Each column can contain several FFT bins. These are aggregate measurements from an uncalibrated receiver.

A CRC catches many accidental storage errors. It provides no assertion about the provenance or authenticity of the file. Live files and simulated files use different flags, and an individual file cannot change its source category during playback.

## Check or recover a file on Linux

Work on a copy of the card contents. [The inspection tool](../../scripts/recording.c) compiles against the same decoder as the firmware, reads one 304-byte record at a time and requires only a C11 compiler.

```bash
scripts/recording.sh RF0001.RFS
scripts/recording.sh --recover rescued.RFS RF0001.RFS
scripts/recording.sh rescued.RFS
```

The second command copies the consecutive valid prefix into an exclusively created new file. It stops before the first damaged or partial record. It leaves the source untouched and refuses an existing output path. It creates no destination when the first row is invalid. No search past a discontinuity, timestamp changes or repairs to invalid measurements are attempted.

Exit 0 means the entire input passed. Exit 1 means an invalid or incomplete record was found, even when a good prefix was recovered. Exit 2 indicates a usage or I/O error. Check a recovered file again before relying on it. If necessary, give the verified copy a free numbered name for the instrument. A long pause in replay masks the trace after 250 ms of recorded time without a frame. The previous history remains visible and the next sample is separated by a break.
