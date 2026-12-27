#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Test original optional Win16 applications and 3D screen savers from the user's drive."""
import argparse
import json
from pathlib import Path
import re
import statistics
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment


SAVERS = {
    'pipes': '三维管道', 'maze': '三维迷宫', 'morph': '三维变形物',
    'text': '三维文字', 'fly': '三维飞行物',
}


def pixels(path):
    ppm = subprocess.check_output(['pngtopnm', path], stderr=subprocess.DEVNULL)
    fmt, dims, depth, data = ppm.split(b'\n', 3)
    assert fmt == b'P6' and depth == b'255'
    w, h = map(int, dims.split())
    assert w * h * 3 == len(data)
    return w, h, data


def sample(path, x, y, w, h):
    width, height, rgb = pixels(path)
    assert x + w <= width and y + h <= height
    return b''.join(rgb[3*(row*width+x):3*(row*width+x+w)] for row in range(y, y+h))


def optional_files(volume):
    # Extract only to the private clone. Do not redistribute these applications.
    for cab, file in [(66, 'cards.dll'), (72, 'winmine.exe'), (72, 'sol.exe'), (72, 'freecell.exe'),
                      (72, 'mshearts.exe')]:
        folder = volume / 'WINDOWS'
        if file.endswith('.dll'):
            folder = folder / 'SYSTEM'
        if any(p.name.lower() == file for p in folder.iterdir()):
            continue
        source = volume / 'WINDOWS/OPTIONS/CABS' / f'WIN98_{cab}.CAB'
        subprocess.run(['cabextract', '-q', '-F', file, '-d', folder, source],
                       capture_output=True, check=True)
        assert (folder / file).read_bytes()[:2] == b'MZ'


def test(args):
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume = base / 'win98'
        clone(args.root.resolve(), volume)

        def launch(name, steps, seconds, saver=False):
            env = dict(environment(volume, 'fex'), NEO98_HOST_INPUT=steps, NEO98_FRAME_TIMES='1')
            shot = base / (name + '.png')
            cmd = [ROOT / 'neo98-arm64', '--drive-c', volume, '--offline', '--no-microphone',
                   '--no-seamless', '--crash-report-dir', base / 'crashes', '--time-limit', str(seconds),
                   '--screenshot', shot]
            if saver:
                env.update(SDL_VIDEODRIVER='x11', NEO98_GPU='vulkan')
                filename = SAVERS[name] + '.scr'
                cmd += ['--desktop', '1024x768', '--exe', 'C:\\WINDOWS\\SYSTEM\\' + filename,
                        '--command', filename + ' /s']
            else:
                env['NEO98_GPU'] = 'software'
                cmd += ['--exe', 'C:\\WINDOWS\\' + name + '.exe']
            proc = subprocess.run(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=seconds+55)
            log = proc.stdout
            assert proc.returncode == 124 and shot.exists(), (name, proc.returncode)
            engine = b'fex purpose=win32-process' if saver else b'unicorn purpose=win16-process'
            assert b'CPU engine=' + engine in log
            assert re.search(rb'^NEO98 Linux state=[01] .* error=\s*$', log, re.M)
            assert not any(s in log for s in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed',
                                              b'Vulkan presentation falls back'))
            shot.replace(output / shot.name)
            return log

        if not args.savers_only:
            optional_files(volume)
            menu = base / 'menu.png'
            log = launch('winmine', f'1:click=96,62;1.6:shot={menu};2:click=128,164;3:tops=3', 4)
            assert 'class=扫雷 title=扫雷'.encode('gbk') in log
            assert 'class=#32770 title=自定义雷区'.encode('gbk') in log
            menu.replace(output / 'menu.png')
            print('Win16 Minesweeper menu and localized custom dialog OK', flush=True)
            before = base / 'before.png'
            log = launch('sol', f'1:shot={before};1.5:click=54,98;2.4:tops=2', 4)
            assert 'class=Solitaire title=纸牌'.encode('gbk') in log
            assert sample(before, 90, 50, 105, 85) != sample(output / 'sol.png', 90, 50, 105, 85)
            print('Win16 Solitaire card draw OK', flush=True)
            log = launch('freecell', f'1:shot={before};1.5:key=71;2.8:tops=2', 4)
            assert 'class=FreeWClass title=空当接龙'.encode('gbk') in log
            assert sample(before, 0, 140, 600, 175) != sample(output / 'freecell.png', 0, 140, 600, 175)
            print('Win16 FreeCell F2 deal OK', flush=True)
            selected = base / 'chosen.png'
            log = launch('mshearts', f'1:type=Neo98;1.5:key=0d;3:shot={before};'
                         '3.3:click=150,393;3.6:click=165,393;3.9:click=181,393;'
                         f'4.2:shot={selected};4.6:click=270,295;6:tops=2', 7)
            assert 'class=AfxFrameOrView title=Microsoft 网上红心大战'.encode('gbk') in log
            # The first three cards lift above the hand. Passing changes
            # the selection and replaces the pass button with confirmation.
            green = sample(before, 146, 336, 40, 13)
            assert len(set(green)) < 5 and max(green) < 200
            assert max(sample(selected, 146, 336, 40, 13)) == 255
            assert sample(selected, 220, 284, 104, 29) != sample(output / 'mshearts.png', 220, 284, 104, 29)
            print('Win16 Hearts offline deal, select and exchange three cards OK', flush=True)
        if args.win16_only:
            return

        results = {}
        for name, title in SAVERS.items():
            earlier = base / 'earlier.png'
            log = launch(name, f'3:shot={earlier}', 11, True)
            w, h, data = pixels(output / (name + '.png'))
            assert (w, h) == (1024, 768) and sum(c > 80 for c in data) > 300, title
            assert pixels(earlier)[2] != data, title
            assert b'SetTimer' in log or b'DrvSwapBuffers' in log, title
            if name == 'text':
                assert b'GetGlyphOutlineA' in log
            events = [int(t) for t in re.findall(rb'^NEO98 DISPLAY us=(\d+)', log, re.M) if int(t) > 2e6]
            assert len(events) >= 110 and events[-1] > 10.8e6, title
            gaps = [(y-x)/1000 for x, y in zip(events, events[1:])]
            result = dict(median_ms=round(statistics.median(gaps), 2), frames=len(events)-1,
                          fps=round(1000/statistics.mean(gaps), 2), max_ms=round(max(gaps), 2))
            print(title, result, flush=True)
            results[title] = result
        (output / 'results.json').write_text(json.dumps(results, ensure_ascii=False, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/classic')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--win16-only', action='store_true')
    group.add_argument('--savers-only', action='store_true')
    test(parser.parse_args())
