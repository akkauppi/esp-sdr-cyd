"""Cross-check the documented RFS1 layout and safe prefix recovery with the device decoder."""
# SPDX-License-Identifier: GPL-3.0-or-later
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]


def fixture(ms, mark=0, flags=9):
    header = struct.pack('<4sIIIIIH6BHHBBHHH', b'RFS1', ms, 2440000, 50000, 0, 0, 1024,
                         80, 80, 67, 45, flags, mark, 65535, 65535, 255, 255, 0, 0, 256)
    body = header + bytes(43 + (i % 12) for i in range(256))
    return body + struct.pack('<I', zlib.crc32(body))


class Recovery(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.base = Path(cls.tmp.name)
        cls.tool = cls.base / 'check-rfs'
        subprocess.run([os.environ.get('CC', 'cc'), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-I', 'main/rf', 'scripts/recording.c', 'main/rf/codec.c', 'main/rf/measurement.c',
                        '-o', cls.tool], cwd=ROOT, check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def invoke(self, contents, *args):
        path = self.base / 'source.RFS'
        path.write_bytes(contents)
        result = subprocess.run([self.tool, *args, path], cwd=self.base, capture_output=True, text=True)
        self.assertEqual(path.read_bytes(), contents)
        return result

    def test_valid(self):
        result = self.invoke(fixture(0) + fixture(100, 2, 73))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('source=simulation records=2 last_ms=100 gaps=1', result.stdout)
        self.assertIn('marks=1', result.stdout)

    def test_bad_prefix_or_empty(self):
        for data in (b'', fixture(1), fixture(0)[:-1], fixture(0, 3)):
            result = self.invoke(data, '--recover', 'bad.RFS')
            self.assertEqual(result.returncode, 1)
            self.assertFalse((self.base / 'bad.RFS').exists())

    def test_recover_complete_prefix(self):
        prefix = fixture(0) + fixture(50)
        corrupt = bytearray(fixture(100))
        corrupt[180] ^= 0x80
        for n, tail in enumerate((b'x', fixture(100)[:-1], fixture(50), corrupt + fixture(150))):
            dest = self.base / f'good-{n}.RFS'
            result = self.invoke(prefix + tail, '--recover', dest)
            self.assertEqual(result.returncode, 1)
            self.assertIn('byte 608', result.stderr)
            self.assertEqual(dest.read_bytes(), prefix)

    def test_no_overwrite(self):
        dest = self.base / 'keep.RFS'
        dest.write_bytes(b'preserve this')
        for path in (dest, self.base / 'source.RFS'):
            result = self.invoke(fixture(0), '--recover', path)
            self.assertEqual(result.returncode, 2)
        self.assertEqual(dest.read_bytes(), b'preserve this')
