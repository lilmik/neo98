#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise GTK file choices and dock actions on a private desktop."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from guest_drive import ROOT, clone, environment, win98_c

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('root', type=Path)
parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
parser.add_argument('--output', type=Path, default=ROOT / 'build/check/handlers')
parser.add_argument('--inside', action='store_true', help=argparse.SUPPRESS)
args = parser.parse_args()
os.umask(0o077)
if args.inside:
    if 'xvfb-run.' not in os.environ.get('XAUTHORITY', '') or not os.environ['DISPLAY'].startswith(':'):
        raise RuntimeError('Expected a private Xvfb display')
    # The upstream activation and minimization tests require a real EWMH
    # window manager. Never attach it to the user's desktop.
    local = ROOT / 'build/local'
    private = dict(os.environ, XDG_DATA_DIRS=str(local / 'usr/share') + ':/usr/share')
    with subprocess.Popen([local / 'usr/bin/openbox', '--sm-disable', '--config-file',
                           local / 'etc/xdg/openbox/rc.xml'], env=private) as manager:
        try:
            for _ in range(100):
                if manager.poll() is not None:
                    raise RuntimeError('Window manager failed to start')
                if b'window id #' in subprocess.check_output(['xprop', '-root', '_NET_SUPPORTING_WM_CHECK'],
                                                             env=dict(private, LC_ALL='C')):
                    break
                time.sleep(.05)
            else:
                raise RuntimeError('No EWMH support on private display')
            raise SystemExit(subprocess.call([sys.executable, ROOT / 'tools/test_linux_desktop.py']))
        finally:
            manager.terminate()
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)
(out / 'results.json').unlink(missing_ok=True)
with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
    base = Path(tmp)
    volume = base / 'win98'
    clone(args.root.resolve(), volume)
    win98_c.snapshot_pristine(volume)
    runtime = base / 'run'
    runtime.mkdir(mode=0o700)
    env = dict(environment(volume, 'fex'), NEO98_TEST_HOST=str(args.binary.resolve(strict=True)),
               NEO98_TEST_OUTPUT=str(base / 'test'), NEO98_GPU='software', NEO98_APP_MODE='1',
               GIO_USE_VFS='local', NO_AT_BRIDGE='1', GDK_SCALE='1', GDK_DPI_SCALE='1',
               SDL_VIDEODRIVER='x11', GDK_BACKEND='x11',
               HOME=tmp, XDG_RUNTIME_DIR=str(runtime), LANG='C.UTF-8')
    for key in ('DISPLAY', 'WAYLAND_DISPLAY', 'NEO98_TEST_UNMAPPED', 'NEO98_WIN98_PRISTINE',
                'NEO98_WIN98_LIVE_ROOT', 'NEO98_ARM64_LAUNCHER', 'GTK_IM_MODULE', 'XMODIFIERS'):
        env.pop(key, None)
    cmd = ['xvfb-run', '-a', '-s', '-screen 0 1280x960x24 -nolisten tcp', 'dbus-run-session', '--',
           sys.executable, __file__, '--inside', volume]
    check = subprocess.run(cmd, cwd=ROOT, env=env, timeout=210)
    evidence = base / 'test'
    if check.returncode:
        # No guest files are retained. Keep private fixture diagnostics.
        for path in evidence.iterdir():
            if path.is_file() and path.suffix in ('.log', '.png'):
                shutil.copyfile(path, out / path.name)
        raise SystemExit(check.returncode)
    data = json.loads((evidence / 'results.json').read_text())
    assert all(data.get(name) for name in ('open', 'game_choice', 'dock', 'file_associations'))
    for name in ('open-question.png', 'results.json'):
        shutil.copyfile(evidence / name, out / name)
