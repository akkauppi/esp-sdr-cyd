#!/usr/bin/env python3
"""Package three validated IDF segments and the version from the image itself."""
# SPDX-License-Identifier: GPL-3.0-or-later
import hashlib
import json
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.export_web_firmware import firmware_version


def validate_version(image, revision, dirty):
    record = firmware_version(image)
    expected = revision + ('-dirty' if dirty else '')
    if not record or record['profile'] != 'esp32' or record['revision'] != expected:
        raise ValueError('Embedded version differs from the checkout. Rebuild before exporting.')
    return record


def check_profile(profile, config):
    settings = set(config.splitlines())
    if (profile not in ('baseline', 'rf') or 'CONFIG_ESP_SDR_CYD=y' not in settings or
            (profile == 'rf') != ('CONFIG_RF_INSTRUMENT=y' in settings)):
        raise ValueError('Not a matching release configuration')


def git(path, *args):
    return subprocess.check_output(['git', '-C', path, *args], text=True).strip()


def package(profile, build, target):
    desc = json.loads((build / 'project_description.json').read_text())
    project = Path(desc['project_path'])
    check_profile(profile, (build / 'sdkconfig').read_text())
    args = json.loads((build / 'flasher_args.json').read_text())
    segments = {int(k, 0): build / v for k, v in args['flash_files'].items()}
    if desc['target'] != 'esp32' or args['flash_settings']['flash_size'] != '4MB':
        raise ValueError('Unexpected chip or flash size')
    if {k: v.name for k, v in segments.items()} != {
            0x1000: 'bootloader.bin', 0x8000: 'partition-table.bin', 0x10000: 'esp_sdr.bin'}:
        raise ValueError('Unexpected flash layout. Check partition table and flash arguments.')
    payload = {addr: src.read_bytes() for addr, src in segments.items()}
    revision = git(project, 'rev-parse', 'HEAD')
    dirty = bool(git(project, 'status', '--porcelain', '--untracked-files=no'))
    version = validate_version(payload[0x10000], revision, dirty)
    files = {hex(addr): dict(name=segments[addr].name, bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
             for addr, data in sorted(payload.items())}
    manifest = dict(profile=profile, chip='esp32', flash_bytes=4194304,
                    revision=revision, dirty=dirty, build_timestamp=version['build_timestamp'],
                    idf_commit=git(desc['idf_path'], 'rev-parse', 'HEAD'),
                    dsp_commit=git(project / 'components/esp-dsp', 'rev-parse', 'HEAD'),
                    segments=files)
    # Complete all validation before touching an existing bundle.
    target.mkdir(parents=True, exist_ok=True)
    for addr, data in payload.items():
        (target / segments[addr].name).write_bytes(data)
    (target / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    (target / 'SHA256SUMS').write_text(''.join(f"{e['sha256']}  {e['name']}\n" for e in files.values()))
    print(f'Flash bundle in {target}')


if __name__ == '__main__':
    package(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]))
