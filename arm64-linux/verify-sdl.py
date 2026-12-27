#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the original Win32 SDL 1.2.15 DLL with its own test programs."""
import argparse
from importlib import import_module
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

graphics = import_module('verify-graphics')
FIXTURES = ROOT / 'build/check/sdl-guest/bin'
# testsprite updates one small rectangle per sprite in windowed mode. Counting
# host submissions alone would miss very low frame rates in that application.
CASES = {
    'dib8': ('SPRITE', '128'),
    'dib32': ('SPRITE', '-width 800 -height 600 -bpp 32 128'),
    'dx16': ('SPRITE', '-directx -width 800 -height 600 -bpp 16 -hw -flip -fullscreen 128'),
    'dx32': ('SPRITE', '-directx -width 800 -height 600 -bpp 32 128'),
    'alpha': ('ALPHA', '-bpp 32 -warp'),
    'palette': ('PALETTE', ''),
    'palette-dx': ('PALETTE', '-directx -fullscreen'),
    'gl-window': ('GL', '-logo'),
    'gl-full': ('GL', '-bpp 32 -fullscreen -logo'),
}


def rgb(path):
    magic, dims, peak, data = subprocess.check_output(['pngtopnm', path], stderr=subprocess.DEVNULL).split(b'\n', 3)
    width, height = map(int, dims.split())
    assert (magic, peak) == (b'P6', b'255') and len(data) == width*height*3
    return data


def run(args):
    if not args.only or not (FIXTURES / 'VIDINFO.EXE').is_file():
        subprocess.run(['bash', 'arm64-linux/build-sdl.sh'], cwd=ROOT, check=True)
    binary = args.binary.resolve(strict=True)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    results = {}
    seconds = args.seconds
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        work = Path(tmp)
        drive = work / 'c'
        clone(args.root.resolve(), drive)
        folder = drive / 'SDLTEST'
        shutil.copytree(FIXTURES, folder)
        env = dict(environment(drive, args.cpu), SDL_VIDEODRIVER='x11', NEO98_FRAME_TIMES='1',
                   NEO98_GPU='vulkan', NEO98_GPU_STATS='1', NEO98_APP_MODE='1',
                   NEO98_HOST_DEADLINE=str(seconds + 18))

        def guest(program, params, steps=''):
            exe = program + '.EXE'
            trace, errors = folder / 'TRACE.TXT', folder / 'ERROR.TXT'
            for path in [trace, errors]:
                path.unlink(missing_ok=True)
            cmd = [binary, '--drive-c', drive, '--offline', '--no-microphone', '--no-seamless',
                   '--desktop', '1024x768', '--refresh-rate', '60', '--crash-report-dir', work / 'crashes',
                   '--time-limit', str(seconds + 14), '--exe', 'C:\\SDLTEST\\' + exe,
                   '--command', (exe + ' ' + params).rstrip()]
            r = subprocess.run(cmd, cwd=work, env=dict(env, NEO98_HOST_INPUT=steps),
                               timeout=seconds+32, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            log = r.stdout
            status = re.search(rb'NEO98 HOST exited code=(\d+)', log)
            assert r.returncode == 0 and status and status[1] == b'0', (
                program, params, r.returncode, status[1] if status else None,
                errors.read_bytes()[:160] if errors.exists() else None)
            assert b'CPU engine=' + args.cpu.encode() + b' purpose=win32-process' in log
            assert not any(x in log for x in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed',
                                              b'Vulkan presentation falls back'))
            assert not errors.stat().st_size, (program, errors.read_bytes()[:160])
            return log, trace.read_text(encoding='ascii', errors='replace')

        for driver in ('windib', 'directx'):
            _, text = guest('VIDINFO', '-directx' if driver == 'directx' else '')
            assert 'Video driver: ' + driver in text and '1024x768' in text, driver

        if not args.only:
            # testalpha binds T to toggle full screen. Check both the window
            # geometry and the pixels outside the original client area.
            shots = [out / (s + '.png') for s in ('window', 'fullscreen', 'restored')]
            for path in shots:
                path.unlink(missing_ok=True)
            log, _ = guest('ALPHA', '-bpp 32 -warp',
                           f'0:wait=SDL_app;1.5:tops=1;2:shot={shots[0]};2.3:key=54;'
                           f'4:tops=1;4.5:shot={shots[1]};5:key=54;6.5:tops=1;'
                           f'7:shot={shots[2]};8:keydown=1b;8.3:keyup=1b')
            frames = re.findall(rb'NEO98 HOST top [^\r\n]+visible=1 frame=([^ ]+) .*class=SDL_app', log)
            assert len(frames) == 3 and frames[0] == frames[2] != frames[1] == b'0,0,640,480', frames
            a, b, c = [rgb(path)[-3:] for path in shots]
            assert a == c and b != a and min(b) > 240, (a, b, c)
            print('SDL window -> fullscreen -> restored, geometry and pixels OK', flush=True)

        for case in args.only or CASES:
            program, params = CASES[case]
            early, final = (out / (case + suffix + '.png') for suffix in ('-first', ''))
            for path in (early, final):
                path.unlink(missing_ok=True)
            # Separate keydown and keyup so testgl sees Escape in its own event
            # loop iteration. Wait for each guest to shut down by itself.
            steps = (f'0:wait=SDL_app;2.2:shot={early};{seconds-1}:shot={final};'
                     f'{seconds}:keydown=1b;{seconds+.25}:keyup=1b')
            log, text = guest(program, params, steps)
            a, b = rgb(early), rgb(final)
            assert len(a) == len(b) and sum(x != y for x, y in zip(a[::7], b[::7])) > 15, case
            # Only the active scene. Palette fade-out after Escape may last
            # several seconds and is included in SDL's own application count.
            frames = [line for line in log.splitlines() if line.startswith(b'NEO98 DISPLAY us=')
                      and int(line.split(b'=')[1].split()[0]) <= seconds * 1000000]
            data = b'\n'.join(frames) + b'\n'
            (out / (case + '.frames')).write_bytes(data)
            metrics = graphics.statistics_for(data, seconds)
            app = re.search(r'([0-9]+(?:\.[0-9]+)?) (?:frames per second|FPS)\b', text, re.I)
            if case == 'dx16':
                assert 'double-buffering enabled' in text and 'uses hardware acceleration' in text
            if program == 'SPRITE':
                assert 'Screen is at ' + case.removeprefix('dib').removeprefix('dx') + ' bits per pixel' in text
            if program == 'GL':
                assert 'NEO98 ICD on Vulkan' in text and "key 'escape' pressed" in text
            if program == 'ALPHA':
                # SDL's testalpha has an explicit 30 Hz timer and reports
                # no app counter. Do not infer one from host submissions.
                assert '32 bits per pixel' in text and metrics['fps'] >= 25
            else:
                assert app, case
                metrics['app_fps'] = float(app[1])
                assert metrics['app_fps'] >= args.min_app_fps, (case, metrics)
                assert metrics['fps'] >= args.min_fps, (case, metrics)
            print(case, 'SDL', metrics.get('app_fps', '30 Hz timer'), 'host', metrics['fps'],
                  'p95', metrics['p95_ms'], 'ms, changed pixels and Escape OK', flush=True)
            results[case] = metrics
    (out / 'results.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/sdl')
    parser.add_argument('--cpu', choices=('fex', 'unicorn'), default='fex')
    parser.add_argument('--seconds', type=int, default=12)
    parser.add_argument('--min-app-fps', type=float, default=55)
    parser.add_argument('--min-fps', type=float, default=57)
    parser.add_argument('--only', nargs='+', choices=CASES)
    options = parser.parse_args()
    if options.seconds < 6:
        parser.error('Use at least six seconds per scene.')
    run(options)
