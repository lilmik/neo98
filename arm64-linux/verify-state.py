#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Save live x86 applications, read them in fresh processes and resume execution."""
import argparse
from importlib import import_module
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from guest_drive import ROOT, clone, environment, win98_c

PANELS = ('SCALE8', 'SCALE16', 'SCALE32', 'PANEL9')


def run(args):
    binary = args.binary.resolve(strict=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume = base / 'C'
        clone(args.root.resolve(), volume)
        gfx = import_module('verify-graphics')
        if any(name in PANELS for name in args.only):
            subprocess.run(['bash', 'arm64-linux/build-graphics.sh'], cwd=ROOT, check=True)
            for name in PANELS:
                shutil.copy2(gfx.FIXTURES / (name + '.EXE'), volume / 'NEODEMO' / (name + '.EXE'))
        env = dict(environment(volume, 'fex'), NEO98_APP_MODE='1',
                   NEO98_DOSBOX_CORE=str(ROOT / 'build/dosbox-pure-host/lib/libdosbox-pure.so'))
        if 'dos' in args.only:
            win98_c.snapshot_pristine(volume)
            out = base / 'dos'
            dos = dict(env, NEO98_TEST_HOST=str(binary), NEO98_TEST_OUTPUT=str(out), NEO98_GPU='software')
            # The upstream test opens GTK's state list and checks the actual window.
            # Restrict it to this virtual display, including the process after restart.
            dos.pop('NEO98_TEST_UNMAPPED')
            command = ['xvfb-run', '-a', '-s', '-screen 0 1280x960x24 -nolisten tcp',
                       sys.executable, ROOT / 'tools/test_linux_savestates.py']
            proc = subprocess.run(command, cwd=ROOT, env=dos, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=750)
            assert proc.returncode == 0, 'DOS state tests failed'
            checks = json.loads((out / 'results.json').read_text())
            del checks['profile']
            assert len(checks) >= 11 and all(v is True for v in checks.values())
            print('DOS state, file position, overlays, D:, GTK and damaged state refusal OK', flush=True)

        for name in args.only:
            if name == 'dos':
                continue
            graphics = name != 'notepad'
            app = 'NEODEMO\\' + name if graphics else 'WINDOWS\\NOTEPAD'
            state = base / (name + '.state')
            clip = base / 'restored.txt'
            mid = base / (name + '-mid.png')
            end = base / (name + '-end.png')
            for saving in (True, False):
                if saving:
                    script = ('2:commit=中文存档;2.5:type=98;' if not graphics else '') + '4:wstate=save'
                else:
                    script = '1:pause=0;'
                    script += (f'3:shot={mid};4.4:shot={end}' if graphics else
                               f'2:ctrl=41;2.5:ctrl=43;3:pbdump={clip}')
                test = dict(env, NEO98_HOST_INPUT=script, NEO98_FRAME_TIMES='1')
                if graphics:
                    test.update(SDL_VIDEODRIVER='x11', NEO98_GPU='vulkan')
                command = [binary, '--drive-c', volume, '--offline', '--no-microphone', '--no-seamless',
                           '--time-limit', '6', '--crash-report-dir', base / 'crashes',
                           '--exe', 'C:\\' + app + '.EXE', '--state-save' if saving else '--state-load', state]
                if name == 'DEMO3D':
                    command += ['--command', 'DEMO3D.EXE 1024x768 32 detail=2']
                if name in PANELS:
                    command += ['--desktop', '1920x1080']
                proc = subprocess.run(command, cwd=ROOT, env=test, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, timeout=80)
                log = proc.stdout
                assert proc.returncode == 124, (name, proc.returncode)
                assert b'CPU engine=fex purpose=win32-process' in log
                assert not any(m in log for m in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed'))
                done = b'saved' if saving else b'loaded'
                match = re.search(rb'^NEO98 HOST state ' + done + rb' .*? ms=([\d.]+)', log, re.M)
                if not match:
                    for line in log.splitlines():
                        if line.startswith((b'NEO98 HOST state ', b'NEO98 STATE ', b'STATE ')):
                            print(line.decode('utf-8', 'replace')[:320], flush=True)
                assert match and state.stat().st_size > 0, (name, done)
                print(name, done.decode(), match[1].decode(), 'ms', flush=True)
                if saving:
                    if name in PANELS:
                        assert gfx.CASES[name + '-FHD'].encode() in log, name
                    if name == 'DEMO3D':
                        assert b'D3DDEMO device TnL HAL' in log
                    elif name == 'GLIDE':
                        assert b'GLIDE read_green=000007e0' in log
                    elif name == 'GLPYR':
                        assert b'NEO98_ICD_on_Vulkan' in log
                    continue
                assert b'pause off (script)' in log
                if graphics:
                    samples = [(int(ts), int(hw)) for ts, hw in
                               re.findall(rb'NEO98 DISPLAY us=(\d+) gpu=(\d+)', log) if int(ts) > 2_000_000]
                    assert len(samples) > 160 and mid.read_bytes() != end.read_bytes(), name
                    if name == 'DEMO3D' or name in PANELS:
                        assert sum(hw for _, hw in samples) > 160
                    if name in PANELS:
                        for shot in (mid, end):
                            assert gfx.picture(shot, name) == (1920, 1080)
                else:
                    assert clip.read_text() == '中文存档98'
                print(name, 'resumed OK', flush=True)
            state.unlink()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'build/neo98-host')
    cases = ['notepad', 'DEMO3D', 'GLIDE', 'GLPYR', 'STAR16', *PANELS, 'dos']
    parser.add_argument('--only', choices=cases, nargs='+', default=cases)
    run(parser.parse_args())
