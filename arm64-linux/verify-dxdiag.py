#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Drive the original Chinese DxDiag in a disposable installation on the real GPU."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

# No WHQL download. Use the display tab of the original DirectX 9.0c dialog.
START = '1.5:shot=prompt.png;2:click=445,367;6:click=200,80;8:tops=2;8.4:shot=display.png;'
DRAW = ('9:click=548,322;10.8:key=0d;13:key=0d;14:shot=bands.png;16.5:key=0d;18:key=0d;'
        '19:shot=blit1.png;20:shot=blit2.png;21:shot=blit3.png;29:key=0d;30.6:key=0d;'
        '31.6:shot=full1.png;32.6:shot=full2.png;33.6:shot=full3.png;43:key=0d;44.5:key=0d;')
CUBES = '9:click=547,352;10.7:key=0d;' + ''.join(
    f'{t}:key=0d;{t+1.5}:shot=cube{v}a.png;{t+4.5}:shot=cube{v}b.png;{t+7.5}:shot=cube{v}c.png;{t+11.5}:key=0d;'
    for t, v in [(12.5, 7), (25.5, 8), (38.5, 9)])
END = ('52:shot=complete.png;54:click=156,457;54.5:ctrl=41;55.1:ctrl=43;'
       '56.2:pbdump=summary.txt;57:menu=quit')


def pixels(path):
    ppm = subprocess.check_output(['pngtopnm', path], stderr=subprocess.DEVNULL)
    fmt, dims, depth, data = ppm.split(b'\n', 3)
    assert (fmt, dims, depth) == (b'P6', b'800 600', b'255') and len(data) == 800*600*3, path.name
    return data


def square(path, window):
    data = pixels(path)
    left, top, width, height = (301, 201, 198, 198) if window else (0, 0, 800, 600)
    area = b''.join(data[3*(y*800+left):3*(y*800+left+width)] for y in range(top, top+height))
    # The 32 px windowed square or the 40 px scaled full-screen square can
    # touch an edge of the crop. Its interior must stay white on black.
    assert all(x in (0, 255) for x in area)
    assert len(area) > 3*area.count(255) and area[0::3] == area[1::3] == area[2::3]
    white = [n for n, value in enumerate(area[::3]) if value]
    assert 880 <= len(white) <= 1700, (path.name, len(white))
    x, y = zip(*[divmod(index, width) for index in white])
    assert len(set(x))*len(set(y)) == len(white) and abs(len(set(x))-len(set(y))) <= 3
    return min(x), min(y)


def check_draw(base, log):
    rgb = pixels(base / 'bands.png')
    middle = rgb[3*(300*800+100):3*(300*800+700):3]
    assert rgb.count(0) > 405000 and rgb.count(255) > 405000
    assert sum(a != b for a, b in zip(middle, middle[1:])) > 36
    assert '黑白交替的方块'.encode('gbk') in log and log.count('是否看见一个跳跃的白色方块'.encode('gbk')) == 2
    for name in ['blit', 'full']:
        positions = [square(base / f'{name}{i}.png', name == 'blit') for i in (1, 2, 3)]
        assert len(set(positions)) > 1, positions


def check_cubes(base, log):
    assert b'NEO98 Vulkan direct presentation 800x600' in log
    assert log.count('旋转立方体'.encode('gbk')) == 3
    frames = [int(s) for s in re.findall(rb'^NEO98 DISPLAY us=(\d+) gpu=1', log, re.M)]
    counts = {}
    for start, version in [(12.5, 7), (25.5, 8), (38.5, 9)]:
        name = f'Direct3D {version}'
        assert ('硬件加速的 ' + name + ' 接口').encode('gbk') in log
        # Count actual host submissions while the cube is active. Timing
        # includes diagnostic readbacks so this is not a paced FPS benchmark.
        stamps = [t for t in frames if start*1e6 <= t < (start+11)*1e6]
        assert len(stamps) >= 500 and stamps[-1]-stamps[0] >= 9e6, (name, len(stamps))
        counts[name] = len(stamps)
        images = []
        for key in 'abc':
            data = pixels(base / f'cube{version}{key}.png')
            assert data.count(0) > 900000
            green = sum(g > r+18 and g > b+13 for r, g, b in zip(data[::3], data[1::3], data[2::3]))
            assert green > 4500, (name, key, green)
            images.append(data)
        for a, b in zip(images, images[1:]):
            assert sum(x != y for x, y in zip(a[1::9], b[1::9])) > 3000, name
    return counts


def assess(base, kind, log):
    assert b'CPU engine=fex purpose=win32-process' in log
    for error in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed', b'Vulkan presentation falls back'):
        assert error not in log, error
    field = re.search(rb'CreateWindow class=Static style=50022080[^\n]+ w=(\d+) h=(\d+)', log)
    assert field and int(field[1]) > 400 and int(field[2]) >= 40, 'truncated driver prompt'
    result = (base / 'summary.txt').read_text()
    labels = ['DirectDraw'] if kind == 'draw' else [f'Direct3D {v}' for v in (7, 8, 9)]
    # The automatic button choices are a means of advancing the wizard.
    # Require independent image checks for each step as well as its verdict.
    for label in labels:
        assert label + ' 测试结果: 所有的测试都很成功。' in result, label
    if kind == 'draw':
        check_draw(base, log)
        return {'DirectDraw': ['bands', 'blit', 'fullscreen']}
    return check_cubes(base, log)


def run(args):
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    report = {}
    for kind, script, names in [
            ('draw', DRAW, ['prompt', 'display', 'bands', 'blit1', 'full1']),
            ('cubes', CUBES, ['cube7b', 'cube8b', 'cube9b'])]:
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
            base = Path(tmp)
            volume = base / 'win98'
            clone(args.root.resolve(), volume)
            env = dict(environment(volume, 'fex'), SDL_VIDEODRIVER='x11', NEO98_GPU='vulkan',
                       NEO98_APP_MODE='1', NEO98_FRAME_TIMES='1', NEO98_HOST_INPUT=START + script + END)
            cmd = [args.binary.resolve(strict=True), '--drive-c', volume, '--offline', '--no-microphone',
                   '--no-seamless', '--desktop', '800x600', '--crash-report-dir', base / 'crashes',
                   '--exe', r'C:\WINDOWS\SYSTEM\DXDIAG.EXE', '--time-limit', '64']
            proc = subprocess.run(cmd, env=env, cwd=base, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=95)
            assert proc.returncode == 0, proc.returncode
            tests = assess(base, kind, proc.stdout)
            report.update(tests)
            for name in names:
                (base / (name+'.png')).replace(out / (name+'.png'))
            (base / 'complete.png').replace(out / (kind + '-complete.png'))
            print('DxDiag', tests, 'PASS', flush=True)
    (out / 'results.json').write_text(json.dumps(report, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/dxdiag')
    run(parser.parse_args())
