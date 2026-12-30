#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the Explorer Close Program regression on a disposable macOS machine clone."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def verify(log):
    frames = log.split('NEO98 HOST tops foreground=')[1:]
    if len(frames) != 12 or 'menu-script quit ok' not in frames[-1]:
        raise RuntimeError('Session stopped before the final Start menu check')

    def visible(frame, klass):
        return set(re.findall(r'HOST top id=(\w+) visible=1 .*? class=' + re.escape(klass) + ' title=', frame))

    first, both, dialog, closed, reopened, menu = frames[6:]
    for index, klass in [(0, '#32768'), (3, 'BaseBar')]:
        popup, interrupted, cancelled = frames[index:index + 3]
        if not visible(popup, klass) or visible(popup, '#32770'):
            raise RuntimeError(f'Expected visible {klass} before Ctrl+Alt+Del')
        if visible(interrupted, klass) or not visible(interrupted, '#32770'):
            raise RuntimeError(f'Close Program did not replace {klass}')
        if visible(cancelled, klass) or visible(cancelled, '#32770'):
            raise RuntimeError(f'{klass} or Close Program still visible after Escape')
        for shell in ('Progman', 'Shell_TrayWnd'):
            if not visible(popup, shell) or visible(popup, shell) != visible(cancelled, shell) or visible(popup, shell) != visible(first, shell):
                raise RuntimeError(f'{shell} changed during the menu interruption')
    survivor = visible(first, 'CabinetWClass')
    if len(survivor) != 1 or len(visible(both, 'CabinetWClass')) != 2:
        raise RuntimeError('Expected two separate Explorer folder windows')
    if not visible(dialog, '#32770') or not visible(reopened, '#32770'):
        raise RuntimeError('Close Program did not open twice')
    for frame in (closed, menu):
        if visible(frame, 'CabinetWClass') != survivor or visible(frame, '#32770'):
            raise RuntimeError('Wrong window closed or Close Program still active')
        for klass in ('Progman', 'Shell_TrayWnd'):
            if not visible(first, klass) or visible(first, klass) != visible(frame, klass):
                raise RuntimeError(f'{klass} did not survive')
    if visible(closed, 'BaseBar') or not visible(menu, 'BaseBar'):
        raise RuntimeError('Start menu did not respond to Ctrl+Esc')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('machine', type=Path, help='idle Windows 98 machine with C/WINDOWS')
    args = parser.parse_args()
    steps = [
        'wait=Shell_TrayWnd|', 'idle=1250', 'rclick=480,300', 'wait=#32768|', 'idle=300', 'tops=1',
        'menu=ctrl-alt-delete', 'idle=550', 'tops=1', 'key=1b', 'idle=350', 'tops=1',
        'ctrl=1b', 'idle=650', 'tops=1',
        'menu=ctrl-alt-delete', 'idle=650', 'tops=1', 'key=1b', 'idle=450', 'tops=1',
        r'guestopen=C:\WINDOWS\SYSTEM', 'idle=1600', 'tops=1',
        r'guestopen=C:\WINDOWS', 'idle=1400', 'tops=1', 'menu=ctrl-alt-delete', 'idle=480', 'tops=1',
        'key=d', 'idle=800', 'tops=1', 'menu=ctrl-alt-delete', 'idle=550', 'tops=1',
        'key=1b', 'idle=350', 'ctrl=1b', 'idle=500', 'tops=1', 'menu=quit',
    ]
    with tempfile.TemporaryDirectory(prefix='neo98-close-') as private:
        root = Path(private)
        for name in ('system', 'settings', 'logs'):
            (root / name).mkdir()
        for name in ('C', 'C.registry', 'C.clock'):
            source = args.machine.resolve() / name
            if source.is_symlink():
                raise ValueError('Expected a self-contained system, not a linked drive')
            if name == 'C' or source.exists():
                subprocess.run(['cp', '-cR', source, root / 'system'], check=True)
        env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
                   NEO98_SETTINGS_DIR=str(root / 'settings'), NEO98_LOG_DIR=str(root / 'logs'),
                   NEO98_HOST_INPUT=';'.join('0:' + step for step in steps), NEO98_HOST_DEADLINE='55')
        result = subprocess.run([args.binary.resolve(), '--machine', root / 'system', '--offline'],
                                env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=75, check=True)
        verify(result.stdout.decode('latin1'))
        print('PASS: Close Program interrupted desktop and Start menus, Escape cancelled, folder closed, '
              'other folder and shell survived, Close Program and Start reopened')


if __name__ == '__main__':
    main()
