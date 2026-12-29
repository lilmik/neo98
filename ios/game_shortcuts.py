#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Create missing Win98 desktop links to existing games on a machine's D drive."""
import argparse
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT)]
from build_host_devices import shortcut  # noqa: E402


def game_link(folder, program, size):
    # Win98 SHELL32 needs a PIDL to resolve these links across volumes.
    # My Computer, fixed disk, then two ASCII 8.3 entries without aliases.
    items = [b'\x1f\x0f' + bytes.fromhex('e04fd020ea3a6910a2d808002b30309d'),
             b'\x23D:\\\0' + bytes(18)]
    for name, kind, length, attrs in ((folder, 0x31, 0, 0x8010), (program, 0x32, size, 0x8020)):
        items.append(struct.pack('<HIIH', kind, length, 0, attrs) + name.encode('ascii') + b'\0\0')
    ids = b''.join(struct.pack('<H', len(item) + 2) + item for item in items) + b'\0\0'
    return shortcut(f'D:\\{folder}\\{program}', f'D:\\{folder}', program, depth=None, item_list=ids)


def add_links(machine):
    desktop = machine / 'C/WINDOWS/Desktop'
    data = machine / 'D'
    if not desktop.is_dir() or not data.is_dir() or data.is_symlink():
        raise ValueError('Expected C/WINDOWS/Desktop and D in the machine directory')
    # Explorer may replace a DOS shortcut with a .pif on first launch.
    existing = {p.stem for p in desktop.iterdir() if p.suffix.lower() in ('.lnk', '.pif')}
    for title, folder, program in [('三国志英杰传', 'EKD', 'REKO3.COM'),
                                   ('魔法少年', 'Elemarts', 'FT.exe'),
                                   ('蜡笔小新', 'CHANGOO', 'SHIN.exe')]:
        target = data / folder / program
        if title in existing or not target.is_file():
            continue
        if folder == 'Elemarts' and not all((target.parent / name).is_file()
                                            for name in ('Arts.dat', 'game00.dat', 'game01.dat')):
            continue
        link = game_link(folder, program, target.stat().st_size)
        with (desktop / (title + '.lnk')).open('xb') as out:
            out.write(link)
        print(f'{title} → D:\\{folder}\\{program}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('machine', type=Path, help='Offline directory containing C and D')
    add_links(parser.parse_args().machine)
