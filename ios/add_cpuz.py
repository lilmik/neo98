#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Add a privately supplied Win9x CPU-Z executable to an offline Win98 drive."""
import argparse
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT)]
from build_host_devices import shortcut  # noqa: E402


TARGET = r'C:\N98TEST\CPUZ\cpuz.exe'
WORKING_DIR = r'C:\N98TEST\CPUZ'


def child(parent, name):
    """Resolve Win98's case-insensitive names without creating duplicates."""
    if not parent.exists():
        return parent / name
    matches = [path for path in parent.iterdir() if path.name.casefold() == name.casefold()]
    if len(matches) > 1:
        raise ValueError(f'Conflicting Windows names in {parent}: {name}')
    return matches[0] if matches else parent / name


def directory(path, *, required=False):
    if path.is_symlink() or (path.exists() and not path.is_dir()):
        raise ValueError(f'Expected a local directory: {path}')
    if required and not path.is_dir():
        raise ValueError(f'Missing directory: {path}')
    return path


def existing_file(path, expected):
    if path.is_symlink():
        raise ValueError(f'Cannot replace a link: {path}')
    if not path.exists():
        return False
    if not path.is_file() or path.read_bytes() != expected:
        raise ValueError(f'Conflicting file: {path}')
    return True


def create_file(path, data):
    # Exclusive creation preserves user files even if another process has
    # created a destination since preflight.
    with path.open('xb') as out:
        try:
            out.write(data)
        except OSError:
            path.unlink()
            raise


def add_cpuz(machine, source):
    machine = directory(Path(machine), required=True)
    source = directory(Path(source), required=True)
    executable = child(source, 'cpuz.exe')
    if executable.is_symlink() or not executable.is_file():
        raise ValueError('Expected a local cpuz.exe in the supplied CPU-Z folder')
    data = executable.read_bytes()
    if not data:
        raise ValueError('The supplied cpuz.exe is empty')

    drive = directory(child(machine, 'C'), required=True)
    windows = directory(child(drive, 'WINDOWS'), required=True)
    desktop = directory(child(windows, 'Desktop'), required=True)
    tests = directory(child(drive, 'N98TEST'))
    program = directory(child(tests, 'CPUZ'))
    links = directory(child(desktop, '系统测试'))
    target = child(program, 'cpuz.exe')
    link = child(links, 'CPU-Z.lnk')
    link_data = shortcut(TARGET, WORKING_DIR, 'CPU-Z', depth=3)

    # A same-title PIF appears as another CPU-Z shortcut in Explorer.
    pif = child(links, 'CPU-Z.pif')
    if pif.exists() or pif.is_symlink():
        raise ValueError(f'Conflicting shortcut: {pif}')
    has_program = existing_file(target, data)
    has_link = existing_file(link, link_data)

    program.mkdir(parents=True, exist_ok=True)
    links.mkdir(exist_ok=True)
    if not has_program:
        create_file(target, data)
    if not has_link:
        create_file(link, link_data)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('machine', type=Path, help='Offline directory containing C')
    parser.add_argument('source', type=Path, help='Private Win9x CPU-Z folder containing cpuz.exe')
    args = parser.parse_args()
    try:
        add_cpuz(args.machine, args.source)
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    print(f'CPU-Z: {TARGET}')
