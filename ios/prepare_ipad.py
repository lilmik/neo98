#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Make one private, transferable test drive from local Windows and benchmark files."""
import argparse
import json
from pathlib import Path
import sys
import tempfile

from simulator import MARK, PROGRAM, ROOT, stage_mark, sha

sys.path.insert(0, str(ROOT / 'tools'))
import win98_package  # noqa: E402
import win98_source  # noqa: E402


def prepare(package, mark, dx, output, checks=None):
    if output.exists():
        raise ValueError('Choose a new output path for the test ZIP')
    if any(p.is_symlink() for p in mark.rglob('*')) or (mark / 'D3DIM700.DLL').exists():
        raise ValueError('Use a stock 3DMark2000 directory without links or local D3DIM700.DLL')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix='.ipad-test-') as scratch:
        base = Path(scratch)
        with win98_source.open_zip(package, system=True) as archive:
            win98_package.check_archive(archive, base)
            win98_package.unpack_package(archive, base)
        drive = base / 'C'
        stage_mark(drive, mark, dx)
        if checks:
            from guest_checks import add_checks
            add_checks(drive, checks)
        win98_package.export_machine(drive, output)
        with win98_source.open_zip(output, system=True) as archive:
            meta = json.loads(archive.read('Neo98.json'))
            paths = [MARK + '/' + PROGRAM, 'WINDOWS/SYSTEM/D3DIM700.DLL', 'WINDOWS/EXPLORER.EXE']
            if checks:
                paths += ['N98TEST/' + name for name in
                          ('CPU98.EXE', 'DEMO3D.EXE', 'CHECK.BAT', 'MEMORY.BAT', 'GAMES.BAT', 'README.TXT')]
            for path in paths:
                if meta['entries']['C/' + path]['sha256'] != sha(drive / path):
                    raise ValueError(f'Test package mismatch in {path}')
            print('System:', meta['language'], 'files and folders:', len(meta['entries']))
            print('D3DIM700.DLL:', meta['entries']['C/WINDOWS/SYSTEM/D3DIM700.DLL']['sha256'])
            print('Total bytes:', sum(item.file_size for item in archive.infolist() if item.filename != 'Neo98.json'))
    print('ZIP bytes:', output.stat().st_size, 'SHA-256:', sha(output))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('--mark', type=Path, required=True)
    parser.add_argument('--dx', type=Path)
    parser.add_argument('--checks', type=Path, metavar='DEMO3D.EXE',
                        help='Add DOS scripts, an x86 check and this Neo98 demo to the zh-CN package')
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    try:
        prepare(args.package, args.mark, args.dx, args.out, args.checks)
    except (ValueError, RuntimeError, OSError, KeyError) as exc:
        parser.error(str(exc))
