"""Host safety checks. These tests never access a serial device."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
import zlib

from scripts import board, measure, package


class BoardTools(unittest.TestCase):
    def test_build_identity(self):
        record = dict(revision='a'*40, profile='esp32', build_date='2026-12-25',
                      build_timestamp='2026-12-25T01:00:00Z')
        image = b'\xe9ESP-SDR-VERSION:' + json.dumps(record).encode() + b'\0'
        self.assertEqual(package.validate_version(image, 'a'*40, False), record)
        for data, rev, dirty in ((image,'a'*40,True), (image,'b'*40,False), (b'\xe9', 'a'*40,False)):
            with self.assertRaises(ValueError):
                package.validate_version(data, rev, dirty)
        config = 'CONFIG_ESP_SDR_CYD=y\nCONFIG_RF_INSTRUMENT=y\n'
        package.check_profile('rf', config)
        with self.assertRaises(ValueError):
            package.check_profile('baseline', config)

    def test_bad_image_rejected_before_connection(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            parts = {}
            for addr, (name, _) in board.SEGMENTS.items():
                data = b'\xe9abc'
                (root / name).write_bytes(data)
                parts[hex(addr)] = dict(name=name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
            (root / 'manifest.json').write_text(json.dumps(dict(profile='rf', chip='esp32',
                                                                 flash_bytes=board.SIZE, segments=parts)))
            self.assertEqual(len(board.bundle(root, 'rf')), 3)
            with self.assertRaises(ValueError):
                board.bundle(root, 'baseline')
            (root / 'esp_sdr.bin').write_bytes(b'\xe9xyz')
            with self.assertRaises(ValueError):
                board.bundle(root, 'rf')

    def test_backup_integrity(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'flash.bin'
            data = bytearray(board.SIZE)
            data[0x1000] = 0xe9
            path.write_bytes(data)
            Path(str(path) + '.sha256').write_text(board.digest(data) + '  flash.bin\n')
            self.assertEqual(board.read_backup(path), data)
            data[-1] = 8
            path.write_bytes(data)
            with self.assertRaises(ValueError):
                board.read_backup(path)
            path.write_bytes(b'123')
            with self.assertRaises(ValueError):
                board.read_backup(path)

    def test_serial_metrics(self):
        line = (b'CYD PRESENT center=2437000 saved=0/80/pk madctl=00 invert=0 test=0 scroll=1 '
                b'lps=22.8 render=12480us ffts=14 span=800 knob=TUNE det=PK lines=101 '
                b'floor=31 peak=2/13 heap=44215/29200\n')
        self.assertEqual(measure.parse(line, True)['span'], 80)
        self.assertIsNone(measure.parse(line[:-1], True))
        self.assertIsNone(measure.parse(b'RF1 heap=345 truncated\n'))
        a = dict(elapsed=1, lines=34, uptime_ms=1000)
        b = dict(elapsed=2, lines=2, uptime_ms=50)
        self.assertEqual(measure.summary([a, b])['restarts'], 1)

    def test_device_diagnostics_integrity_and_timing(self):
        message = (b'RF1 lines=30 uptime_ms=1725 heap=94000 min_heap=93000 largest=32768 stack=5500 '
                   b'render_us=24100 ready_ms=472 row_serial=30 series=1 shown=32 cap_bp=118')
        valid = message + f' crc={zlib.crc32(message)}\n'.encode()
        first = measure.parse(valid)
        self.assertEqual(first['cap_bp'], 118)
        self.assertIsNone(measure.parse(valid.replace(b'94000', b'94001')))
        self.assertIsNone(measure.parse(message + b'\n'))
        self.assertIsNone(measure.parse(valid[:-1]))
        first['elapsed'] = 1.0
        second = dict(first, elapsed=2, uptime_ms=2725, lines=48, row_serial=48, shown=50)
        report = measure.summary([first,second])
        self.assertEqual(report['missed_heartbeats'], 0)
        self.assertEqual(report['waterfall_lps'], 18)
        self.assertEqual(report['display_fps'], 18)
        second.update(paused=1, series=2, uptime_ms=910)
        report = measure.summary([first,second])
        self.assertEqual(report['series_changes'], 1)
        self.assertEqual(report['restarts'], 1)
        self.assertEqual(report['nonlive_observations'], 1)
