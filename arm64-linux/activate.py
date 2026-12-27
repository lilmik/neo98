#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Select the default machine and install a user-local applications menu entry."""
import argparse
import fcntl
import os
from pathlib import Path
import subprocess
import tempfile

from guest_drive import ROOT, win98_c
from linux_desktop_install import MIME_TYPES, register_types


def replace(path, data):
    path.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        stream.write(data.encode('utf-8'))
    os.replace(stream.name, path)


def quoted(path):
    name = str(path)
    if any(c in name for c in '\n\r"\\$' + chr(96)):
        raise ValueError('Unsupported character in launcher path')
    return '"' + name.replace('%', '%%') + '"'


PANEL_APPS = ('SCALE8', 'SCALE16', 'SCALE32', 'PANEL9')


def add_panels(machine):
    """Add only our high-resolution examples, without replacing an existing file."""
    folder = machine / 'NEODEMO'
    if folder.is_symlink() or not (folder / 'DEMO3D.EXE').is_file():
        raise ValueError('Expected the installed Neo98 demo folder')
    with Path(str(machine) + '.host-lock').open('a+b') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit('Close the running DirectX machine before adding the demos')
        names = {p.name.upper(): p for p in folder.iterdir()}
        pending = {}
        for name in PANEL_APPS:
            exe = name + '.EXE'
            contents = (ROOT / 'build/check/graphics' / exe).read_bytes()
            if not contents.startswith(b'MZ'):
                raise ValueError(exe)
            if exe in names:
                if names[exe].is_symlink() or names[exe].read_bytes() != contents:
                    raise FileExistsError(names[exe])
            else:
                pending[folder / exe] = contents
        with tempfile.TemporaryDirectory(dir=machine.parent) as work:
            for path, contents in pending.items():
                staged = Path(work) / path.name
                staged.write_bytes(contents)
                os.link(staged, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--original', type=Path, help='Keep a second entry for the original installation')
    parser.add_argument('--installed', action='store_true', help='Use the private copy made by install-local.py')
    parser.add_argument('--panels', action='store_true', help='Add 4K examples and two launcher actions')
    args = parser.parse_args()
    os.umask(0o077)
    machine = args.root.resolve(strict=True)
    original = args.original.resolve(strict=True) if args.original else None
    for path in (machine, original):
        if path is not None and (not win98_c.ready(path) or win98_c.ansi_codec(path) != 'cp936' or
                                 not win98_c.journal(path).is_file()):
            raise SystemExit('Expected a Chinese Windows 98 SE drive with a registry')
    data = Path(os.getenv('XDG_DATA_HOME') or Path.home() / '.local/share')
    local = data / 'neo98/arm64/current'
    runtime = local if args.installed else ROOT
    program = runtime / 'neo98-arm64'
    if not os.access(program, os.X_OK) or not os.access(runtime / 'build/neo98-host', os.X_OK):
        raise SystemExit('Build the ARM64 host first')
    config = Path(os.getenv('XDG_CONFIG_HOME') or Path.home() / '.config') / 'neo98'
    apps = data / 'applications'
    selection = config / 'machine-path'
    launch = apps / 'neo98-arm64.desktop'
    if selection.exists() and selection.read_text().strip() not in ('', str(machine), str(original or '')):
        raise SystemExit('A different default machine is configured. Name it with --original to preserve it.')
    if launch.exists() and not any(str(where / 'neo98-arm64') in launch.read_text() for where in (local, ROOT)):
        raise SystemExit('The launcher name is in use by another installation')
    dx = ' · DirectX 9.0c' if win98_c.path('WINDOWS/SYSTEM/D3D9.DLL', machine) else ''
    entry = f"""[Desktop Entry]
Type=Application
Name=Neo98 (Windows 98 SE{dx})
Name[zh_CN]=Neo98（Windows 98 SE 简体中文{dx}）
Comment=Run Windows 98 SE applications with FEXCore and Vulkan
Comment[zh_CN]=运行 Windows 98 SE 应用和游戏
Exec={quoted(program)} --open %f
Icon={runtime / 'docs/images/icon.png'}
Terminal=false
Categories=System;Emulator;
MimeType={';'.join(MIME_TYPES)};
"""
    actions = {}
    if args.panels and not dx:
        raise SystemExit('The shader example requires the DirectX 9.0c machine')
    if args.panels or (dx and all((machine/'NEODEMO'/(name+'.EXE')).is_file() for name in PANEL_APPS)):
        for key, api, exe in (('Draw4K', 'DirectDraw', 'SCALE32'), ('Shader4K', 'Direct3D 9', 'PANEL9')):
            command = (f'--drive-c {quoted(machine)} --offline --no-microphone --no-seamless '
                       f'--desktop 3840x2160 --refresh-rate 60 --exe C:/NEODEMO/{exe}.EXE')
            actions[key] = (f'{api} 4K demo', f'{api} 4K 演示', command)
    if original and original != machine:
        actions['Original'] = ('Original Windows 98 SE', '打开 Windows 98 SE 原版安装',
                               f'--drive-c {quoted(original)} --offline --no-microphone')
    if actions:
        entry += 'Actions=' + ';'.join(actions) + ';\n'
        for key, (name, title, command) in actions.items():
            entry += (f'\n[Desktop Action {key}]\nName={name}\nName[zh_CN]={title}\n'
                      f'Exec={quoted(program)} {command}\n')
    launch.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=apps) as tmp:
        staged = Path(tmp) / launch.name
        staged.write_text(entry)
        subprocess.run(['desktop-file-validate', staged], check=True)
        if args.panels:
            add_panels(machine)
        if not (config / 'settings.ini').exists():
            replace(config / 'settings.ini', '# Neo98 settings\nseamless = 0\nonline = 0\naudio.microphone = 0\n')
        replace(selection, str(machine) + '\n')
        os.replace(staged, launch)
    register_types(launch)
    print('Selected', machine)
    print('Launcher', launch)


if __name__ == '__main__':
    main()
