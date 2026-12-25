#!/usr/bin/env python3
"""Read or replace firmware locally. No auto-discovery, whole-chip erase or eFuse writes."""
# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import stat

ROOT = Path(__file__).resolve().parents[1]
SIZE = 4 * 1024 * 1024
SEGMENTS = {0x1000: ('bootloader.bin', 0x7000), 0x8000: ('partition-table.bin', 4096),
            0x10000: ('esp_sdr.bin', SIZE - 0x10000)}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def bundle(path, profile):
    manifest = json.loads((path / 'manifest.json').read_text())
    if (manifest['chip'], manifest['profile'], manifest['flash_bytes']) != ('esp32', profile, SIZE):
        raise ValueError('Wrong chip, profile or flash size')
    if set(manifest['segments']) != {hex(n) for n in SEGMENTS}:
        raise ValueError('Unexpected segment offsets')
    parts = []
    for addr, (name, limit) in SEGMENTS.items():
        entry = manifest['segments'][hex(addr)]
        if entry['name'] != name:
            raise ValueError(f'Unexpected filename at {addr:#x}')
        data = (path / name).read_bytes()
        if not 0 < len(data) <= limit or len(data) != entry['bytes'] or digest(data) != entry['sha256']:
            raise ValueError(f'Invalid size or checksum for {name}')
        if addr != 0x8000 and data[:1] != b'\xe9':
            raise ValueError(f'{name} is not an ESP image')
        parts.append((addr, data))
    return parts


def read_backup(path):
    if path.stat().st_size != SIZE:
        raise ValueError('Expected a 4 MiB backup')
    checksum = Path(str(path) + '.sha256').read_text().split()[0]
    data = path.read_bytes()
    if digest(data) != checksum or data[0x1000] != 0xe9:
        raise ValueError('Backup hash or ESP32 bootloader magic mismatch')
    return data


def save_backup(tool, esp):
    out = Path.home() / '.local/share/esp-sdr-cyd/backups'
    out /= datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')
    out.mkdir(parents=True, mode=0o700, exist_ok=False)
    backup = out / 'flash.bin'
    data = tool.read_flash(esp, 0, SIZE, no_progress=True)
    if not data or len(data) != SIZE:
        raise ValueError('Incomplete flash read')
    backup.write_bytes(data)
    tool.verify_flash(esp, [(0, data)])
    Path(str(backup) + '.sha256').write_text(f'{digest(data)}  flash.bin\n')
    print(f'Verified private backup in {backup}')
    return backup


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['identify', 'backup', 'verify', 'flash', 'restore'])
    parser.add_argument('port', type=Path, help='local serial device, preferably /dev/serial/by-id/...')
    parser.add_argument('--backup', type=Path, help='existing full backup of this board with .sha256')
    parser.add_argument('--profile', choices=['rf', 'baseline'], default='rf')
    parser.add_argument('--baud', type=int, choices=[115200, 230400, 460800], default=230400)
    args = parser.parse_args()
    if args.action in ('restore', 'verify') and args.backup is None:
        parser.error('specify --backup PATH')
    if args.action in ('identify', 'backup') and args.backup is not None:
        parser.error('backup always writes a fresh private directory')
    if not stat.S_ISCHR(args.port.stat().st_mode):
        parser.error('expected a local serial port')
    os.umask(0o077)
    data = read_backup(args.backup) if args.backup else None
    parts = []
    if args.action == 'flash':
        parts = bundle(ROOT / 'artifacts' / args.profile, args.profile)
    import esptool as tool
    esp = tool.detect_chip(str(args.port))
    try:
        if esp.CHIP_NAME != 'ESP32':
            raise ValueError('This profile requires an original ESP32')
        if esp.get_secure_boot_enabled() or esp.get_flash_encryption_enabled():
            raise ValueError('Secure boot or flash encryption enabled. Stopping.')
        esp = tool.run_stub(esp)
        if args.baud != 115200:
            esp.change_baud(args.baud)
        tool.attach_flash(esp)
        size = tool.detect_flash_size(esp)
        print(f'{esp.get_chip_description()}, {esp.get_crystal_freq()} MHz crystal, {size} flash')
        if size != '4MB':
            raise ValueError('This profile requires 4 MB flash')
        if args.action == 'backup':
            save_backup(tool, esp)
        elif args.action == 'verify':
            tool.verify_flash(esp, [(0, data)])
        elif args.action in ('flash', 'restore'):
            if args.action == 'restore':
                parts = [(0, data)]
            elif not args.backup:
                save_backup(tool, esp)
            tool.write_flash(esp, parts, no_progress=True, skip_flashed=True)
            tool.verify_flash(esp, parts)
    finally:
        try:
            tool.reset_chip(esp)
        finally:
            esp._port.close()


if __name__ == '__main__':
    main()
