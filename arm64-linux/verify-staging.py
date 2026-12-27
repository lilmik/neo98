#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the DOS setup source on a temporary FAT32 disk without a product key."""
import argparse
import json
from pathlib import Path
import tempfile
import time

from guest_drive import ROOT, win98_c
import setup_win98 as setup
import win98_folder
import win98_iso


def check(iso):
    sha256 = win98_c.sha256(iso)
    known = json.loads((ROOT / 'tools/win98_isos.json').read_text())['isos']
    if not any(item.get('language') == 'CN' and item.get('sha256') == sha256 for item in known):
        raise SystemExit('Expected a pinned Simplified Chinese Windows 98 SE ISO')
    setup.language = 'CN'
    files = {name: (lba, size) for name, (lba, size, flags) in win98_iso.setup_files(iso).items()
             if not flags & 2}
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        work = Path(tmp)
        disk = work / 'test.raw'
        volume = f'{disk}@@{setup.PARTITION_OFFSET}'
        setup.prepare_disk(disk)
        setup.stage_finish(disk, work)
        start = time.monotonic()
        setup.stage_cabinets(iso, disk, work)
        duration = time.monotonic() - start
        fat = win98_folder.Volume(disk, setup.PARTITION_OFFSET)
        staged = set()
        try:
            with iso.open('rb') as cd:
                for entry in win98_folder.walk(fat, oem='cp936'):
                    path = entry['path'].upper()
                    if not path.startswith('NEO98/WIN98/') or entry['attributes'] & win98_folder.DIRECTORY:
                        continue
                    name = path.split('/')[-1]
                    lba, size = files[name]
                    cd.seek(lba * setup.CD_SECTOR)
                    data = cd.read(size)
                    assert len(data) == entry['size'] == size, name
                    assert fat.read_chain(entry['cluster'], size) == data, name
                    staged.add(name)
        finally:
            fat.file.close()
        assert set(files) == staged, (len(staged), len(files))
        print(f'{len(staged)} files copied in {duration:.2f} s and verified byte for byte')
        for path in ('WINDOWS', 'WINDOWS/SYSTEM', 'WINDOWS/SYSTEM/PRECOPY'):
            setup.run('mmd', '-i', volume, '::/' + path)
        lba, size = files['BASE6.CAB']
        with iso.open('rb') as cd:
            cd.seek(lba * setup.CD_SECTOR)
            data = bytearray(cd.read(size))
        data[8192:16384] = bytes(8192)
        setup.fat_copy(volume, data, '::/WINDOWS/SYSTEM/PRECOPY/BASE6.CAB', work)
        assert setup.verify_precopy(iso, disk) == 1
        assert setup.verify_precopy(iso, disk) == 0
        print('PRECOPY offline repair and repeat check OK')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('iso', type=Path)
    check(parser.parse_args().iso.resolve(strict=True))
