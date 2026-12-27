#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Use the upstream fake platform with a private folder, two virtual controllers and the Win98 CPLs."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment, win98_c


def run(args):
    subprocess.run(['bash', 'arm64-linux/build-devices.sh', '--tests'], cwd=ROOT, check=True)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    results = {}
    for mode in ('api', 'ui'):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as temp:
            work = Path(temp)
            volume = work / 'c'
            clone(args.root.resolve(), volume)
            shutil.copy2(ROOT / 'build/check/devices-bin/GUEST.EXE', volume / 'GUEST.EXE')
            fixture = work / 'fake'
            fixture.mkdir()
            (fixture / 'HELLO.TXT').write_bytes(b'USB content')
            env = dict(environment(volume, args.cpu), SDL_JOYSTICK_HIDAPI='0', SDL_JOYSTICK_DEVICE='/dev/null',
                       NEO98_DOSBOX_CORE=str(ROOT / 'build/dosbox-pure-host/lib/libdosbox-pure.so'),
                       LD_LIBRARY_PATH=str(ROOT / 'build/unicorn-host/lib')+':'+os.environ.get('LD_LIBRARY_PATH', ''))
            cmd = [ROOT / 'build/check/test-host-devices', r'C:\GUEST.EXE' if mode == 'api' else '--ui',
                   fixture, '--drive-c', volume]
            result = subprocess.run(cmd, cwd=work, env=env, timeout=122, stdout=subprocess.PIPE, stderr=-2)
            log = result.stdout
            if result.returncode == 77:
                raise SystemExit('Another controller is present. Only the two virtual controllers are supported in this test.')
            marker = b'HOST DEVICES ' + (b'GUEST PASS' if mode == 'api' else b'UI PASS')
            if result.returncode or marker not in log:
                raise RuntimeError((mode, result.returncode,
                                    [s[:160] for s in log.splitlines() if b'Assertion' in s or b'HARDWARE' in s][-3:]))
            assert b'CPU engine=' + args.cpu.encode() in log and b'FAULT BOX' not in log
            for rel in ('NEO98HW.EXE', 'CAMERA.EXE', 'SYSTEM/NEO98CAP.DRV', 'SYSTEM/NEO98FF.DLL',
                        'Start Menu/Programs/附件/娱乐/摄像头.lnk'):
                target = win98_c.path('C:\\WINDOWS\\' + rel.replace('/', '\\'), volume)
                source = 'CAMERA.LNK' if rel.endswith('.lnk') else Path(rel).name
                assert target and target.read_bytes() == (ROOT / 'build/host-devices' / source).read_bytes(), rel
            if mode == 'api':
                motors = re.search(rb'HARDWARE rumble calls=(\d+) peak=(\d+) last=(\d+)', log)
                assert motors and int(motors[1]) >= 2 and 39000 <= int(motors[2]) <= 40000 and int(motors[3]) == 0
                results[mode] = dict(peak=int(motors[2]), stop=int(motors[3]))
                print('Virtual DirectInput controllers, WinMM, force feedback start/stop, removable media and camera OK', flush=True)
            else:
                for name in ('controllers', 'original-power', 'devices', 'autoplay', 'wifi', 'status'):
                    shutil.copyfile(fixture / (name + '.png'), out / (name + '.png'))
                text = (fixture / 'power-text.txt').read_bytes()
                assert b'42%' in text.replace(b' ', b'')
                results[mode] = dict(battery_percent=42, manual_drive_unmounted=True)
                print('Chinese game controllers, automatic tray, manual media policy and battery status OK', flush=True)
    (out / 'results.json').write_text(json.dumps(results, indent=2)+'\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--cpu', choices=('fex', 'unicorn'), default='fex')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/devices')
    run(parser.parse_args())
