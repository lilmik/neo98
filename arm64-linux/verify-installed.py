#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Start the deployed executable through Gio in a disposable user profile."""
import argparse
import fcntl
import hashlib
from importlib import import_module
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from guest_drive import ROOT, clone, environment, win98_c


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'build/neo98-host')
    parser.add_argument('--runtime', type=Path, help='Directory containing the installed neo98-arm64')
    parser.add_argument('--iso', type=Path)
    args = parser.parse_args()
    os.umask(0o077)
    gfx = import_module('verify-graphics')
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume = base / '系统盘 C'
        clone(args.root.resolve(), volume)
        env = dict(environment(volume, 'fex'), HOME=tmp, NEO98_GPU='vulkan',
                   SDL_VIDEODRIVER='x11', GDK_BACKEND='x11', NEO98_GPU_STATS='1',
                   NEO98_HOST_DEADLINE='18', NO_AT_BRIDGE='1', GIO_USE_VFS='local')
        for key in ('NEO98_WIN98_ROOT', 'WAYLAND_DISPLAY', 'NEO98_ARM64_LAUNCHER', 'NEO98_SETTINGS_FILE'):
            env.pop(key, None)
        if 'XAUTHORITY' not in env:
            env['XAUTHORITY'] = str(Path.home() / '.Xauthority')
        local = base / 'data/neo98/arm64/current'
        if args.runtime:
            local.parent.mkdir(parents=True)
            local.symlink_to(args.runtime.resolve(strict=True))
        else:
            cmd = [sys.executable, ROOT / 'arm64-linux/install-local.py', '--binary', args.binary.resolve(strict=True)]
            if args.iso:
                cmd.extend(['--iso', args.iso.resolve(strict=True)])
            subprocess.run(cmd, env=env, cwd=ROOT, check=True)
        if not (gfx.FIXTURES / 'PANEL9.EXE').exists():
            subprocess.run(['bash', 'arm64-linux/build-graphics.sh'], cwd=ROOT, check=True)
        activate = [sys.executable, ROOT / 'arm64-linux/activate.py', volume, '--installed', '--panels']
        for _ in range(2):
            subprocess.run(activate, env=env, cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
        desktop = base / 'data/applications/neo98-arm64.desktop'
        assert '--open %f' in desktop.read_text() and str(local) in desktop.read_text()
        assert not (base / 'config/mimeapps.list').exists()
        for key in ('NEO98_TOOLKIT', 'QEMU_MODULE_DIR', 'TESSDATA_PREFIX', 'NEO98_DOSBOX_CORE',
                    'NEO98_SHADERC_LIBRARY', 'LD_LIBRARY_PATH', 'PYTHONPATH', 'NEO98_SETUP_SCRIPT', 'NEO98_CPU'):
            env.pop(key, None)
        env['PATH'] = '/usr/bin:/bin'
        code = """
from gi.repository import Gio
import sys
app = Gio.DesktopAppInfo.new_from_filename(sys.argv[1])
assert app and app.supports_files()
if sys.argv[2]:
    assert sys.argv[2] in app.list_actions()
    app.launch_action(sys.argv[2], Gio.AppLaunchContext())
else:
    assert app.launch([], Gio.AppLaunchContext())
"""
        for action, name in [('', 'Explorer'), ('Draw4K', 'SCALE32'), ('Shader4K', 'PANEL9')]:
            shot = base / (name + '.png')
            env['NEO98_HOST_INPUT'] = ((f'0:wait=Shell_TrayWnd;2:shot={shot};3:menu=quit') if not action else
                                      f'3:shot={shot};3.8:keydown=1b;4:keyup=1b')
            run = subprocess.run(['/usr/bin/python3', '-c', code, desktop, action], cwd=base,
                                 env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=40)
            log = run.stdout
            finished = b'NEO98 HOST exited code=0 ' if action else b'NEO98 HOST menu-script quit ok'
            if run.returncode or not shot.is_file() or finished not in log:
                for line in log.splitlines():
                    if line.startswith((b'NEO98 HOST ', b'NEO98 Linux ', b'ERROR', b'Traceback', b'  File ', b'AssertionError')):
                        print(line.decode('utf-8', 'replace')[:160])
                raise AssertionError((name, run.returncode, shot.exists()))
            assert b'CPU engine=fex purpose=win32-process' in log and b'FAULT BOX' not in log
            with Path(str(volume) + '.host-lock').open('a+b') as lock:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            if action:
                assert b'NEO98 Vulkan direct presentation' in log
                assert gfx.picture(shot, name) == (3840, 2160)
            else:
                assert gfx.picture(shot) == (800, 600)
                for rel in ['NEO98HW.EXE', 'SYSTEM/NEO98FF.DLL', 'SYSTEM/NEO98CAP.DRV',
                            'CAMERA.EXE', 'Start Menu/Programs/附件/娱乐/摄像头.lnk']:
                    expected = 'CAMERA.LNK' if rel.endswith('.lnk') else Path(rel).name
                    actual = win98_c.path('C:\\WINDOWS\\' + rel.replace('/', '\\'), volume)
                    assert actual and actual.read_bytes() == (local / 'share/neo98' / expected).read_bytes(), rel
                print('Installed tray and controller driver on the cloned guest OK', flush=True)
            print(name, 'Gio launch and clean exit OK', flush=True)
        settings = (base / 'config/neo98/settings.ini').read_text()
        assert 'online = 0' in settings and 'audio.microphone = 0' in settings
        checksum = hashlib.sha256((local / 'build/neo98-host').read_bytes()).hexdigest()
        assert checksum == hashlib.sha256(args.binary.read_bytes()).hexdigest()
        print('Verified installed host SHA-256', checksum)


if __name__ == '__main__':
    main()
