#!/usr/bin/env python3
"""Sample read-only diagnostics and detect device resets. Stdout is JSON Lines."""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
from contextlib import contextmanager
from datetime import datetime, timezone
import json
from pathlib import Path
import statistics
import sys
import time
import zlib


def parse(raw, baseline=False):
    marker = b'CYD PRESENT ' if baseline else b'RF1 '
    if marker not in raw or not raw.endswith(b'\n'):
        return None
    try:
        pairs = raw.split(marker, 1)[1].strip().decode('ascii').split()
        fields = dict(p.split('=', 1) for p in pairs)
        if baseline:
            free, largest = fields['heap'].split('/')
            return dict(lines=int(fields['lines']), render_us=int(fields['render'][:-2]),
                        heap=int(free), largest=int(largest), lps=float(fields['lps']),
                        ffts=int(fields['ffts']), scroll=int(fields['scroll']),
                        center=int(fields['center']), span=int(fields['span']) / 10,
                        madctl=int(fields['madctl'], 16), invert=int(fields['invert']))
        result = {key: int(value) for key, value in fields.items()}
        payload = marker + raw.split(marker, 1)[1].rsplit(b' crc=', 1)[0]
        if zlib.crc32(payload) != result.pop('crc', None):
            return None
        for key in ('lines', 'uptime_ms', 'heap', 'min_heap', 'largest', 'stack', 'render_us', 'ready_ms'):
            if result[key] < 0:
                return None
        return result
    except (ValueError, KeyError, UnicodeError):
        return None


def summary(samples):
    if not samples:
        return {'observations': 0}
    out = {'observations': len(samples), 'seconds': round(samples[-1]['elapsed'] - samples[0]['elapsed'], 2)}
    for key in ('lines', 'render_us', 'lps', 'ffts', 'fps10', 'rows10', 'redraw10', 'fft_s', 'cap_bp', 'fft_bp',
                'heap', 'min_heap', 'largest', 'stack', 'sd_stack', 'poll_us', 'response_us', 'ready_ms',
                'failures', 'lcd_faults', 'sd_errors', 'drops', 'uptime_ms',
                'rows', 'series', 'row_serial', 'shown', 'live', 'clips', 'rails', 'taps',
                'max_interval_us', 'max_response_us', 'long_frames', 'late_taps'):
        vals = [r[key] for r in samples if key in r]
        if key in ('cap_bp', 'fft_bp'):
            vals = [v for v in vals if v != 65535]
        if vals:
            out[key] = dict(min=min(vals), median=statistics.median(vals), max=max(vals))
    out['restarts'] = sum(b['lines'] < a['lines'] or b.get('uptime_ms', 0) < a.get('uptime_ms', 0)
                          for a, b in zip(samples, samples[1:]))
    first, last = samples[0], samples[-1]
    if 'uptime_ms' in last:
        out['on_device_seconds'] = round((last['uptime_ms'] - first['uptime_ms']) / 1000, 3)
        out['longest_observation_gap_s'] = round(max((b['elapsed'] - a['elapsed']
                                                     for a, b in zip(samples, samples[1:])), default=0), 3)
        out['missed_heartbeats'] = sum(
            abs((b['elapsed'] - a['elapsed']) - (b['uptime_ms'] - a['uptime_ms']) / 1000) >
            1.0 + 0.02 * (b['elapsed'] - a['elapsed']) for a, b in zip(samples, samples[1:]))
        out['minimum_free_change_B'] = last.get('min_heap', 0) - first.get('min_heap', 0)
        out['free_change_B'] = last.get('heap', 0) - first.get('heap', 0)
        out['nonlive_observations'] = sum(
            bool(r.get('paused') or r.get('page') or r.get('mode') or r.get('rx_bad')) for r in samples)
        out['series_changes'] = sum(a.get('series') != b.get('series') for a, b in zip(samples,samples[1:]))
        out['stalled_intervals'] = sum(a['lines'] == b['lines'] for a,b in zip(samples,samples[1:]))
        # Counts can diverge. In particular, a running receiver alone says
        # nothing about the progress of the history or completed LCD transfers.
        out['progress_faults'] = {
            counter: sum(b[counter] <= a[counter] for a, b in zip(samples, samples[1:]))
            for counter in ('live', 'lines', 'row_serial', 'shown') if all(counter in r for r in samples)
        }
        if 'row_serial' in last and out['on_device_seconds'] > 0:
            out['waterfall_lps'] = round((last['row_serial'] - first['row_serial']) / out['on_device_seconds'], 3)
        if 'shown' in last and out['on_device_seconds'] > 0:
            out['display_fps'] = round((last['shown'] - first['shown']) / out['on_device_seconds'], 3)
    if out['seconds']:
        out['observed_lps'] = round((samples[-1]['lines'] - samples[0]['lines']) / out['seconds'], 3)
    return out


@contextmanager
def diagnostic_reader(port, *, baseline=False, reset=False):
    """Call the yielded function for one sample, or None after a timeout.

    On Linux a normal RF read only needs a raw file descriptor. Leave both
    modem-control lines to the driver. pySerial setting DTR and RTS one after
    another during open can reset an auto-programming CH340 board.
    """
    if sys.platform.startswith('linux') and not (baseline or reset):
        import fcntl
        import os
        import select
        import termios
        import tty
        fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            tty.setraw(fd, termios.TCSANOW)
            cfg = termios.tcgetattr(fd)
            cfg[4] = cfg[5] = termios.B1000000
            cfg[2] &= ~termios.CRTSCTS
            cfg[2] |= termios.CLOCAL | termios.CREAD
            termios.tcsetattr(fd, termios.TCSANOW, cfg)
            termios.tcflush(fd, termios.TCIFLUSH)

            def read_one(timeout):
                end = time.monotonic() + timeout
                buf = b''
                while time.monotonic() < end:
                    if os.write(fd, b'RF?\n') != 4:
                        raise OSError('Incomplete RF status request')
                    until = min(end, time.monotonic() + 0.3)
                    while (left := until - time.monotonic()) > 0:
                        if not select.select([fd], [], [], left)[0]:
                            break
                        data = os.read(fd, 4096)
                        if not data:
                            raise OSError('Device disconnected')
                        buf += data
                        while b'\n' in buf:
                            line, buf = buf.split(b'\n', 1)
                            item = parse(line + b'\n')
                            if item is not None:
                                return item
                        buf = buf[-1024:]
                return None

            yield read_one
        finally:
            os.close(fd)
        return

    import serial
    dev = serial.Serial(port=None, baudrate=2000000 if baseline else 1000000, timeout=0.15,
                        write_timeout=0.5, exclusive=True)
    dev.dtr = dev.rts = False
    dev.port = str(port)
    with dev:
        if reset:
            dev.rts = True
            time.sleep(0.12)
            dev.rts = False

        def read_serial(timeout):
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                dev.write(b'CYD?\nRELEASE\n' if baseline else b'RF?\n')
                until = time.monotonic() + 0.3
                while time.monotonic() < until:
                    item = parse(dev.read_until(b'\n', 1024), baseline)
                    if item is not None:
                        return item
            return None

        yield read_serial


def completed(samples, *, started, interval, seconds, timeouts, strict):
    report = summary(samples)
    report.update(timeouts=timeouts, started_utc=started, ended_utc=datetime.now(timezone.utc).isoformat(timespec='seconds'),
                  interval_s=interval, requested_s=seconds)
    failed = bool(timeouts or report['restarts'])
    if strict:
        failed |= any(report[key] for key in ('nonlive_observations', 'missed_heartbeats', 'series_changes',
                                               'stalled_intervals'))
        failed |= len(report['progress_faults']) != 4 or any(report['progress_faults'].values())
        failed |= report['on_device_seconds'] < seconds or report['seconds'] < seconds
        failed |= report['longest_observation_gap_s'] > interval * 1.1 + 2
        failed |= any(report[key]['max'] for key in ('failures','lcd_faults','sd_errors','drops')
                      if key in report)
        failed |= any(r.get('nvs_bad') for r in samples)
        report['continuous_live'] = not failed
    return report, bool(failed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('port', type=Path)
    parser.add_argument('--baseline', action='store_true', help='CYD? temporarily pauses the unmodified fork')
    parser.add_argument('--seconds', type=float, default=60)
    parser.add_argument('--interval', type=float, default=5)
    parser.add_argument('--summary', type=Path, help='also write the final JSON report to PATH')
    parser.add_argument('--strict-live', action='store_true',
                        help='fail on a frozen display, mode change, restart, stalled acquisition, or peripheral fault')
    parser.add_argument('--reset', action='store_true', help='pulse EN via RTS once on start')
    args = parser.parse_args()
    if args.baseline and args.strict_live:
        parser.error('strict monitoring requires the standalone instrument')
    if args.seconds <= 0 or args.interval < 0.25:
        parser.error('positive duration and interval of at least 0.25 s required')
    samples = []
    timeouts = 0
    with diagnostic_reader(args.port, baseline=args.baseline, reset=args.reset) as read_one:
        started = datetime.now(timezone.utc).isoformat(timespec='seconds')
        start = time.monotonic()
        due = start
        while True:
            time.sleep(max(0, due - time.monotonic()))
            item = read_one(6 if not samples else 1.5)
            if item is None:
                if not samples:
                    raise SystemExit('No matching firmware diagnostics within six seconds')
                timeouts += 1
                print('No diagnostic reply', file=sys.stderr)
            else:
                item['elapsed'] = round(time.monotonic() - start, 3)
                samples.append(item)
                print(json.dumps(item), flush=True)
                if len(samples) == 1:
                    due = time.monotonic()
            if samples and time.monotonic() - start - samples[0]['elapsed'] >= args.seconds:
                if not args.strict_live or samples[-1]['uptime_ms'] - samples[0]['uptime_ms'] >= args.seconds * 1000:
                    break
                # A drifting clock should not silently shorten the hardware run.
                if time.monotonic() - start >= args.seconds * 1.02 + 2 * args.interval + 10:
                    break
            due = max(due + args.interval, time.monotonic() + 0.05)
    report, failed = completed(samples, started=started, interval=args.interval, seconds=args.seconds,
                               timeouts=timeouts, strict=args.strict_live)
    result = json.dumps(report, indent=2)
    if args.summary:
        args.summary.write_text(result + '\n')
    print(result, file=sys.stderr)
    return int(failed)


if __name__ == '__main__':
    sys.exit(main())
