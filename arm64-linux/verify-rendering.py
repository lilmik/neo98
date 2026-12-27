#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the upstream palette, texture, buffer and pointer fixtures on a CP936 system."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

FIXTURES = ROOT / 'build/check/rendering'
PROGRAMS = ('TEXMAT', 'NOTEX', 'ALPHA', 'PALS', 'BIND', 'EXECST', 'GUTIL', 'VIDEO',
            'REOPEN', 'MODE', 'PALETTE', 'GLSWAP', 'POINTER')
COLORS = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0))


def matrices(lines):
    # For a world vertex, coordinate count + 1 is the translation row.
    # A pretransformed vertex already has final texture coordinates.
    seen = set()
    for line in lines:
        m = re.fullmatch(r'(RGB|HAL|TNL) (world|transformed) coordinates (\d) row (\d): (.*)', line)
        if not m:
            continue
        device, mode, count, row, color = m.groups()
        seen.add((device, mode, count, row))
        if device == 'RGB' and count != '2':
            continue
        translated = mode == 'world' and int(count) + 1 == int(row)
        assert color == ('texel 1,2' if translated else 'texel 0,0'), line
    assert lines[-1] == 'end' and all(sum(tag[0] == x for tag in seen) == 24 for x in ('RGB', 'HAL', 'TNL'))
    return dict(cases=len(seen))


def no_texture(lines):
    def near(a, b):
        return all(abs((a >> n & 255) - (b >> n & 255)) <= 2 for n in (0, 8, 16))

    draws = {'RGB': set(), 'HAL': set()}
    reference = False
    for line in lines:
        m = re.fullmatch(r'(HAL|RGB) (\d+ \d+) textured (\w+) (\w+) without (\w+) (\w+)', line)
        if m:
            draws[m[1]].add(m[2])
            c, a, color, alpha = (int(n, 16) for n in m.groups()[2:])
            assert near(color, 0x204060) and near(alpha, 0x404040), line
            if m[1] == 'RGB' and not near(c, 0x204060) and not near(a, 0x404040):
                reference = True
    assert reference and lines[-1] == 'end' and draws['RGB'] <= draws['HAL']
    assert 'stages weight 204060 first ffc060 second ff8000 both 204060' in lines
    return {tag: len(rows) for tag, rows in draws.items()}


def execute(name, rows):
    if name == 'EXECST':
        assert rows == [(i, 0) for i in range(1, 16)]
    elif name == 'BIND':
        assert len(rows) == 8 and [dict(rows)[100+i] for i in range(4)] == [4] * 4
        assert [dict(rows)[200+i] for i in range(4)] == [0x7e0, 0x7e0, 0xf800, 0x7e0]
    elif name == 'PALS':
        assert rows[-1] == (899, 0)
        assert [dict(rows)[107+i*10] for i in range(80)] == [0x1f if i & 1 else 0x7e0 for i in range(80)]
    elif name == 'ALPHA':
        assert len(rows) == 152
        for key, pixel in rows:
            ref, alpha, func = key >> 16, key >> 8 & 255, key & 255
            assert 1 <= func <= 8
            passed = (False, alpha < ref, alpha == ref, alpha <= ref, alpha > ref, alpha != ref,
                      alpha >= ref, True)[func - 1]
            assert pixel == (0xf800 if passed else 0x1f), (key, pixel)
    else:
        raise ValueError(name)
    return dict(records=len(rows))


def steps(name, folder):
    def shot(t, i):
        return f'{t:.2f}:shot={folder / (str(i) + ".ppm")}'

    if name in ('MODE', 'PALETTE'):
        return shot(3, 0)
    if name == 'GLSWAP':
        return ';'.join(['0:wait=GLSwapCopy'] + [shot(t, i) for i, t in enumerate([1.5, 4, 6.5])])
    if name == 'POINTER':
        return ';'.join(['0:wait=DDPointer', '2:move=300,250'] + [shot(3 + i / 10, i) for i in range(30)]
                        + ['6.5:menu=quit'])
    return ''


def image(folder, i=0):
    magic, dims, color, pixels = (folder / f'{i}.ppm').read_bytes().split(b'\n', 3)
    w, h = map(int, dims.split())
    assert magic == b'P6' and color == b'255' and len(pixels) == w * h * 3

    def sample(x, y):
        pos = (y * w + x) * 3
        return tuple(pixels[pos:pos+3])
    return w, h, sample


def validate(name, log, report, volume):
    if name in ('TEXMAT', 'NOTEX'):
        return (matrices if name == 'TEXMAT' else no_texture)((volume / (name + '.TXT')).read_text().splitlines())
    if name in ('ALPHA', 'PALS', 'BIND', 'EXECST'):
        return execute(name, list(struct.iter_unpack('<II', (report / 'EXECUTE.BIN').read_bytes())))
    if name == 'GUTIL':
        rows = list(struct.iter_unpack('<II', (volume / 'GU.BIN').read_bytes()))
        assert [n for n, _ in rows] == list(range(478))
        values = [x for _, x in rows]
        # Upload, two readbacks from different mip levels and the sampled YIQ texture.
        assert values[-10:] == [1, 1, 31, 128, 160, 1, 65504, 0xffffffff, 1, 65535], values[-12:]
        return dict(words=len(values))
    if name == 'VIDEO':
        assert b'DDRAW VIDEO MEMORY returned' in log
        return dict(returned=True)
    if name == 'REOPEN':
        assert log.count(b'DDREOPEN child pixels PASS') == 3
        return dict(children=3)
    if name in ('MODE', 'PALETTE'):
        w, h, sample = image(report)
        if name == 'MODE':
            pixels = [sample(w*x//4, h*y//4) for y in (1, 3) for x in (1, 3)]
        else:
            assert list(struct.iter_unpack('<II', (report / 'PALETTE.BIN').read_bytes())) == [(i, 0) for i in range(1, 12)]
            pixels = [sample(w*(1+2*i)//8, h//2) for i in range(4)]
        assert tuple(pixels) == COLORS, pixels
        return dict(size=(w, h), rgb=pixels)
    if name == 'GLSWAP':
        assert b'SWAP front green PASS' in log and b'SWAP back retained PASS' in log
        colors = [image(report, i)[2](120, 100) for i in range(3)]
        assert colors == [COLORS[1], COLORS[1], COLORS[0]], colors
        return dict(rgb=colors)
    if name == 'POINTER':
        assert b'DDPOINTER running' in log
        for i in range(30):
            w, h, sample = image(report, i)
            assert (w, h) == (800, 600)
            pixels = [sample(x, y) for x in range(300, 314) for y in range(250, 272)]
            assert pixels.count((255, 255, 255)) >= 30 and pixels.count((0, 0, 0)) >= 20, i
        return dict(shots=30)
    raise ValueError(name)


def run(args):
    binary = args.binary.resolve(strict=True)
    if not args.only or not all((FIXTURES / (n + '.EXE')).is_file() for n in args.only):
        subprocess.run(['bash', 'arm64-linux/build-rendering.sh'], cwd=ROOT, check=True)
    results = {}
    for engine in args.cpu:
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
            base = Path(tmp)
            volume = base / 'c'
            clone(args.root.resolve(), volume)
            for name in args.only or PROGRAMS:
                report = base / name
                report.mkdir()
                exe = name + '.EXE'
                shutil.copyfile(FIXTURES / exe, report / exe)
                env = dict(environment(volume, engine), NEO98_GPU='vulkan', SDL_VIDEODRIVER='x11',
                           NEO98_HOST_INPUT=steps(name, report), NEO98_HOST_DEADLINE='60')
                command = [binary, '--drive-c', volume, '--drive', 'E=' + str(report), '--offline',
                           '--no-microphone', '--no-seamless', '--crash-report-dir', base / 'crashes',
                           '--exe', 'E:\\' + exe]
                if name == 'POINTER':
                    # SDL only gives mouse focus to a mapped window. Use a separate
                    # X server and CPU Vulkan for this cursor check, never the user's seat.
                    for var in ('DISPLAY', 'WAYLAND_DISPLAY', 'NEO98_TEST_UNMAPPED'):
                        env.pop(var, None)
                    lvp = '/usr/share/vulkan/icd.d/lvp_icd.aarch64.json'
                    env.update(GDK_BACKEND='x11', GDK_SCALE='1', VK_ICD_FILENAMES=lvp, VK_DRIVER_FILES=lvp)
                    command = ['xvfb-run', '-a', '-s', '-screen 0 1024x768x24 -nolisten tcp', *command]
                proc = subprocess.run(command, env=env, cwd=ROOT, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, timeout=90)
                log = proc.stdout
                done = b'NEO98 HOST menu-script quit ok' if name == 'POINTER' else b'NEO98 HOST exited code=0 '
                try:
                    assert not proc.returncode and done in log, proc.returncode
                    assert b'CPU engine=' + engine.encode() + b' purpose=win32-process' in log
                    assert not any(x in log for x in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed',
                                                      b'Vulkan presentation falls back'))
                    data = validate(name, log, report, volume)
                    print(engine, name, data, 'OK', flush=True)
                except Exception:
                    print(engine, name, 'failed', flush=True)
                    for line in log.splitlines():
                        if line.startswith((b'NEO98 HOST ', b'NEO98 Vulkan', b'DDRAW ', b'SWAP')):
                            print(line[:134].decode('utf-8', 'replace'))
                    raise
                if name in results:
                    assert data == results[name]['result']
                else:
                    digest = hashlib.sha256((report / exe).read_bytes()).hexdigest()
                    results[name] = dict(sha256=digest, result=data, engines=[])
                results[name]['engines'].append(engine)
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / 'results.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/rendering')
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--cpu', nargs='+', choices=('fex', 'unicorn'), default=['fex', 'unicorn'])
    parser.add_argument('--only', nargs='+', choices=PROGRAMS)
    run(parser.parse_args())
