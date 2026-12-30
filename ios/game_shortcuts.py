#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Group known Win98 game shortcuts in the desktop Games folder, offline."""
import argparse
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT)]
from build_host_devices import shortcut  # noqa: E402


def game_link(folder, program, size, drive='D', *, arguments=''):
    # Win98 SHELL32 needs a PIDL to resolve these links across volumes.
    # My Computer, fixed disk, then two ASCII 8.3 entries without aliases.
    items = [b'\x1f\x0f' + bytes.fromhex('e04fd020ea3a6910a2d808002b30309d'),
             b'\x23' + drive.encode('ascii') + b':\\\0' + bytes(18)]
    for name, kind, length, attrs in ((folder, 0x31, 0, 0x8010), (program, 0x32, size, 0x8020)):
        items.append(struct.pack('<HIIH', kind, length, 0, attrs) + name.encode('ascii') + b'\0\0')
    ids = b''.join(struct.pack('<H', len(item) + 2) + item for item in items) + b'\0\0'
    link = shortcut(f'{drive}:\\{folder}\\{program}', f'{drive}:\\{folder}', program, depth=None, item_list=ids)
    if arguments:
        # StringData follows the working directory and precedes ExtraData.
        # Keep the original ANSI Win98 link format and set HasArguments.
        flags = struct.unpack_from('<I', link, 20)[0] | 0x20
        data = arguments.encode('cp1252')
        link = (link[:20] + struct.pack('<I', flags) + link[24:-4]
                + struct.pack('<H', len(data)) + data + link[-4:])
    return link


def matching_pif(program, path):
    """Keep a DOS program's launch settings when creating a desktop entry."""
    pif = program.with_name(program.stem.upper() + '.PIF')
    if pif.is_symlink() or not pif.is_file() or pif.stat().st_size > 0x1000:
        return None
    data = pif.read_bytes()
    # Standard PIF header fields, as read by src/win98_pifmgr.h. Only use
    # absolute paths so a copy in a different directory still works.
    if not data.startswith(b'MICROSOFT PIFEX\0', 0x171):
        return None
    target = path.encode('ascii').lower()
    if (data[0x24:0x63].split(b'\0', 1)[0].lower() == target and
            data[0x65:0xa5].split(b'\0', 1)[0].lower() == target.rsplit(b'\\', 1)[0]):
        return data
    return None


def move_link(source, games, title, target):
    """Keep the Explorer-generated ID list and any custom launch settings."""
    dest = games / (title + source.suffix)
    if dest.exists() or dest.is_symlink() or source.is_symlink() or not source.is_file():
        return False
    data = source.read_bytes()
    if target.encode('ascii').lower() + b'\0' not in data.lower():
        return False  # A custom link with the same title but a different program.
    if source.parent != games and target.startswith('C:') and source.suffix.lower() == '.lnk':
        # The PAL link on Desktop has a relative path as well as its absolute one.
        relative = b'..\\..\\' + target[3:].encode('ascii')
        field = struct.pack('<H', len(relative)) + relative
        if field in data:
            new_field = struct.pack('<H', len(relative) + 3) + b'..\\' + relative
            with dest.open('xb') as out:
                out.write(data.replace(field, new_field, 1))
            source.unlink()
            return True
    source.rename(dest)
    return True


def add_links(machine):
    desktop = machine / 'C/WINDOWS/Desktop'
    games = desktop / '游戏'
    if not desktop.is_dir() or desktop.is_symlink() or games.is_symlink():
        raise ValueError('Expected a local Win98 desktop directory')
    games.mkdir(exist_ok=True)

    # Win98 can convert a .lnk to a .pif on first DOS launch. Move the
    # existing PIF intact so the user's fullscreen and memory settings stay.
    def links(path):
        return {p.stem: p for p in path.iterdir() if p.suffix.lower() in ('.lnk', '.pif')}

    existing, loose = links(games), links(desktop)
    for title, drive, folder, program in [
            ('仙剑奇侠传98', 'C', 'PAL98', 'PAL.EXE'),
            ('三国志英杰传', 'D', 'EKD', 'REKO3.COM'),
            ('轩辕剑', 'D', 'SWD', 'Play.bat'),
            ('轩辕剑贰', 'D', 'SWD2', 'SWD2.EXE'),
            ('轩辕剑外传·枫之舞', 'D', 'SWDA', 'SWDA.EXE'),
            ('魔法少年', 'D', 'Elemarts', 'FT.exe'),
            ('蜡笔小新（粤语）', 'D', 'CHANGOO', 'SHIN.exe'),
            ('蜡笔小新（台配国语）', 'D', 'SHINTW', 'SHIN.exe')]:
        target = machine / drive / folder / program
        if (machine / drive).is_symlink() or not target.is_file():
            continue
        if folder == 'SWD' and not all((target.parent / name).is_file()
                                       for name in ('ASMDRV.EXE', 'RPG.EXE')):
            continue
        if folder == 'Elemarts' and not all((target.parent / name).is_file()
                                            for name in ('Arts.dat', 'game00.dat', 'game01.dat')):
            continue
        if folder == 'Elemarts':
            setup_title = '魔法少年设置'
            setup_link = games / (setup_title + '.lnk')
            if setup_title not in existing and not setup_link.exists() and not setup_link.is_symlink():
                with setup_link.open('xb') as out:
                    out.write(game_link(folder, program, target.stat().st_size, drive, arguments='setup'))
                print(f'{setup_title} → {drive}:\\{folder}\\{program} setup')
        old = '蜡笔小新' if folder == 'CHANGOO' else title
        if title in existing:
            continue
        path = f'{drive}:\\{folder}\\{program}'
        source = existing.get(old) or loose.get(title) or loose.get(old)
        if source:
            if not move_link(source, games, title, path):
                continue
        else:
            # Explorer can consume the first double click just converting a
            # DOS link to a PIF. Start with the working PIF when available.
            link = matching_pif(target, path) if folder in ('EKD', 'SWD', 'SWD2', 'SWDA') else None
            suffix = '.pif' if link else '.lnk'
            if not link:
                link = game_link(folder, program, target.stat().st_size, drive)
            with (games / (title + suffix)).open('xb') as out:
                out.write(link)
        print(f'{title} → {path}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('machine', type=Path, help='Offline directory containing C and D')
    add_links(parser.parse_args().machine)
