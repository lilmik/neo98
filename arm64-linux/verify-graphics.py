#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure x86 guests on an unmapped X11 window with the real Vulkan device."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil
import statistics
import struct
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

FIXTURES = ROOT / 'build/check/graphics'
CASES = {
    'STAR8': 'SCROLL depth=8 sprites=96',
    'STAR16': 'SCROLL depth=16 sprites=96',
    'STAR32': 'SCROLL depth=32 sprites=96',
    'DEMO3D': 'D3DDEMO device TnL HAL',
    'D3D7': 'NEO98 Vulkan direct presentation',
    'D3D8': 'D3DPYR texture=00000000',
    'D3D9': 'D3DPYR texture=00000000',
    'SHADER9': 'D3DPYR set_pixel_shader=00000000',
    'GLPYR': 'NEO98_ICD_on_Vulkan',
    'GLTEXT': 'NEO98_ICD_on_Vulkan',
    'GLIDE': 'GLIDE done=00000001',
    'DEMO3D-FHD': 'D3DDEMO device TnL HAL',
    'DEMO3D-WIDE': 'D3DDEMO device TnL HAL',
    'SCALE8-FHD': 'SCROLL StretchBlt from 640x480',
    'SCALE8-UHD': 'SCROLL StretchBlt from 640x480',
    'SCALE16-FHD': 'SCROLL StretchBlt from 640x480',
    'SCALE16-UHD': 'SCROLL StretchBlt from 640x480',
    'SCALE32-FHD': 'SCROLL StretchBlt from 640x480',
    'SCALE32-QHD': 'SCROLL StretchBlt from 640x480',
    'SCALE32-UHD': 'SCROLL StretchBlt from 640x480',
    'PANEL9-FHD': 'D3DPYR set_pixel_shader=00000000',
    'PANEL9-QHD': 'D3DPYR set_pixel_shader=00000000',
    'PANEL9-UHD': 'D3DPYR set_pixel_shader=00000000',
    'PANEL8-FHD': 'D3DPYR texture=00000000',
    'PANEL8-UHD': 'D3DPYR texture=00000000',
    'D9FULL-FHD': 'D3DPYR texture=00000000',
    'D9FULL-UHD': 'D3DPYR texture=00000000',
    'GLFULL-FHD': 'NEO98_ICD_on_Vulkan',
    'GLFULL-UHD': 'NEO98_ICD_on_Vulkan',
    'GLMULTI-FHD': 'NEO98_ICD_on_Vulkan',
    'GLMULTI-UHD': 'NEO98_ICD_on_Vulkan',
}
MODES = {'FHD': '1920x1080', 'QHD': '2560x1440', 'UHD': '3840x2160', 'WIDE': '2048x1152'}


def picture(path, program=''):
    # Guest screenshots use the native host's lossless 8-bit RGB writer.
    ppm = subprocess.check_output(['pngtopnm', str(path)], stderr=subprocess.DEVNULL)
    head, dims, limit, data = ppm.split(b'\n', 3)
    width, height = map(int, dims.split())
    assert (head, limit) == (b'P6', b'255') and len(data) == 3 * width * height
    samples = [data[i:i+3] for i in range(0, len(data), max(13, width // 50) * 3)]
    assert len(set(samples)) >= 3 and sum(max(c) > 160 for c in samples) > 30, 'empty or dark frame'
    if program == 'GLMULTI':
        # Two texture units, with a translation on the first texture matrix.
        # Check the colours on both sides of the quadrants and the border.
        colors = [bytes.fromhex(rgb) for rgb in ('202000', '0000c0', '008000', '400000')]
        for iy in range(1, 40):
            for ix in range(1, 40):
                if ix in (4, 20, 36) or iy in (4, 20, 36):
                    continue
                pixel = (iy*height//40 * width + ix*width//40)*3
                index = (iy > 20)*2 + (ix > 20)
                expected = colors[index] if 4 < ix < 36 and 4 < iy < 36 else bytes.fromhex('000040')
                assert data[pixel:pixel+3] == expected, (ix, iy, data[pixel:pixel+3], expected)
    if program == 'PANEL9':
        # Check both odd boundary positions and the moving strip. The pyramid
        # may cover the centre, so probe the left and right background edges.
        for y in range(height):
            v = y * 64 // height
            row = data[y*width*3:(y+1)*width*3]
            if 5 <= v < 8:
                strip = bytes.fromhex('33c5c8')
                left = row.find(strip) // 3
                first = left * 64 // width
                assert 0 <= first <= 60
                right = ((first + 4) * width + 63) // 64
                sky = bytes.fromhex('0b2854')
                assert row == sky * left + strip * (right-left) + sky * (width-right)
            else:
                rgb = bytes.fromhex('0b2854' if v < 13 else '112953' if v >= 47 else '000040')
                assert row[:3] == row[-3:] == rgb, (y, row[:3], row[-3:])
    if program.startswith('SCALE'):
        # Every block must be a repeat of a single source pixel. This covers
        # fractional scale factors and detects half-texel shifts and seams.
        edges = [(x * width + 639) // 640 for x in range(641)]
        for y in range(480):
            top = (y * height + 479) // 480
            bottom = ((y + 1) * height + 479) // 480
            pixels = data[top*width*3:(top+1)*width*3]
            row = b''.join(pixels[x*3:x*3+3] * (right-x) for x, right in zip(edges, edges[1:]))
            assert data[top*width*3:bottom*width*3] == row * (bottom-top), y
    return width, height


def statistics_for(log, seconds):
    # Exclude only the first two seconds. Measure completed host submissions,
    # not a game's count of calls to Present, and preserve all slow frames.
    events = [(int(us), int(gpu)) for us, gpu in re.findall(rb'^NEO98 DISPLAY us=(\d+) gpu=(\d+)', log, re.M)
              if int(us) >= 2_000_000]
    assert len(events) > 2, 'no display submissions'
    assert events[0][0] < 2_150_000 and events[-1][0] >= (seconds - .15) * 1e6, 'incomplete run'
    dt = [(b[0] - a[0]) / 1000 for a, b in zip(events, events[1:])]
    q = statistics.quantiles(dt, n=100, method='inclusive')
    return dict(fps=round(1000 / statistics.mean(dt), 2), frames=len(dt),
                p50_ms=round(q[49], 2), p95_ms=round(q[94], 2), p99_ms=round(q[98], 2),
                max_ms=round(max(dt), 2), over_25ms=sum(t > 25 for t in dt),
                direct_percent=round(100 * sum(g for _, g in events) / len(events), 1))


def check_scene(log, shot, mode='1024x768'):
    # A D3D mode can be scaled into a smaller host canvas. Verify the actual
    # guest detail level and the swapchain extent independently.
    for evidence in (b'D3DDEMO device TnL HAL', b'D3DDEMO floor DXT1', b'D3DDEMO cube map',
                     b'D3DDEMO bump map', b'triangles=18288', b'NEO98 Vulkan direct presentation'):
        assert evidence in log, evidence
    assert picture(shot) == tuple(map(int, mode.split('x')))


def run(args):
    if not args.only or not (FIXTURES / 'DEMO3D.EXE').is_file():
        subprocess.run(['bash', 'arm64-linux/build-graphics.sh'], cwd=ROOT, check=True)
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume, report = base / 'win98', base / 'report'
        clone(args.root.resolve(), volume)
        report.mkdir()
        programs = volume / 'GFXCHECK'
        programs.mkdir()
        for exe in FIXTURES.glob('*.EXE'):
            shutil.copyfile(exe, programs / exe.name)
        env = dict(environment(volume, args.cpu), SDL_VIDEODRIVER='x11', NEO98_FRAME_STATS='1',
                   NEO98_FRAME_TIMES='1', NEO98_PRESENT_STATS='1', NEO98_GPU='vulkan', NEO98_GPU_STATS='1')
        if args.uncapped:
            env['NEO98_UNCAPPED'] = '1'

        def guest(name, seconds):
            program, _, suffix = name.partition('-')
            mode = MODES.get(suffix, '1024x768' if program == 'DEMO3D' else None)
            exe = program + '.EXE'
            command = exe + (f' {mode} 32 detail=2' if program == 'DEMO3D' else '')
            shot = args.output / (name + '.png')
            cmd = [args.binary, '--drive-c', volume, '--drive', 'E=' + str(report),
                   '--offline', '--no-microphone', '--no-seamless', '--time-limit', str(seconds),
                   '--refresh-rate', '60', '--crash-report-dir', base / 'crashes', '--screenshot', shot,
                   '--exe', 'C:\\GFXCHECK\\' + exe, '--command', command]
            if mode:
                cmd.extend(['--desktop', mode])
            r = subprocess.run(cmd, env=env, cwd=ROOT, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, timeout=seconds + 45)
            log = r.stdout
            assert b'CPU engine=' + args.cpu.encode() + b' purpose=win32-process' in log
            assert not any(t in log for t in [b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed',
                                              b'Vulkan presentation falls back', b'SCROLL error'])
            if name not in CASES:
                assert r.returncode == 0 and b'NEO98 HOST exited code=0 ' in log, (name, r.returncode)
                return
            assert r.returncode == 124 and shot.exists(), (name, r.returncode)
            assert CASES[name].encode() in log, (name, 'missing renderer confirmation')
            if name == 'GLIDE':
                for s in (b'read_red=0000f800', b'read_green=000007e0', b'read_background=00000008'):
                    assert s in log, s
            if program in ('SHADER9', 'PANEL9'):
                for s in (b'set_vertex_shader=00000000', b'event_query=00000000', b'render_target=00000000'):
                    assert s in log, s
            if name.startswith(('D3D', 'SHADER', 'DEMO')):
                assert b'NEO98 Vulkan direct presentation' in log
            if program == 'DEMO3D':
                check_scene(log, shot, mode)
            result = statistics_for(log, seconds)
            result['picture'] = picture(shot, program)
            if mode:
                assert result['picture'] == tuple(map(int, mode.split('x')))
            if suffix:
                sizes = re.findall(rb'NEO98 Vulkan direct presentation (\d+)x(\d+)', log)
                if sizes:
                    result['output'] = tuple(map(int, sizes[-1]))
                if program.startswith('SCALE'):
                    assert f'SCROLL depth={program[5:]} sprites=96'.encode() in log
                if program in ('PANEL8', 'D9FULL'):
                    assert result['direct_percent'] >= 99 and sizes, result
                if program in ('GLFULL', 'GLMULTI'):
                    assert b'GLPYR fail' not in log
                    for key, actual in zip((b'max_width', b'max_height'), result['picture']):
                        advertised = re.search(rb'GLPYR ' + key + rb'=([0-9a-fA-F]+)', log)
                        assert advertised and int(advertised[1], 16) >= actual
                accelerated = ('PANEL9', 'SCALE8', 'SCALE16', 'SCALE32', 'GLFULL', 'GLMULTI')
                if program in accelerated and not env.get('NEO98_VULKAN_NO_BLIT'):
                    totals = re.search(rb'VULKAN STATS .*?readbacks=(\d+).*?blits=(\d+)', log)
                    assert totals, name
                    result['readbacks'], result['blits'] = map(int, totals.groups())
                    if program == 'SCALE8':
                        assert result['readbacks'] == 0, result
                    else:
                        assert result['blits'] >= result['frames'] and result['readbacks'] <= 6, result
                    assert result['direct_percent'] >= 99 and sizes, result
            # Keep only time series and rendering evidence, never a guest registry dump.
            (args.output / (name + '.frames')).write_bytes(b'\n'.join(
                line for line in log.splitlines() if line.startswith((b'NEO98 FRAMES ', b'NEO98 DISPLAY us=',
                    b'NEO98 Vulkan direct', b'NEO98 PRESENT ', b'OutputDebugString SCROLL ',
                    b'OutputDebugString D3DDEMO ', b'OutputDebugString D3DPYR ', b'DDRAWDRIVER display mode ',
                    b'OutputDebugString GLPYR ', b'VULKAN STATS '))) + b'\n')
            return result

        if not args.uncapped and not args.only:
            guest('LEGACY', 15)
            # TEXTURE and OFFSCREENPLAIN in video and system memory.
            rows = list(struct.iter_unpack('<6I', (report / 'LEGACY.BIN').read_bytes()))
            assert len(rows) == 4 * 12
            for n, row in enumerate(rows):
                test, item = divmod(n, 12)
                answer = {3: 1, 4: 1, 9: 0x123456}.get(item, 0)
                assert row == (test, item, 0x88760082 if item == 6 else 0, answer, 0, 0), row
            print('Direct3D Texture and Texture2 OK, 48 checks', flush=True)
            guest('EXECUTE', 15)
            pixels = dict(struct.iter_unpack('<II', (report / 'EXECUTE.BIN').read_bytes()))
            assert pixels[179] == 0
            assert [pixels[107 + i * 10] for i in (0, 1, 3, 4, 6)] == [0x7e0, 0, 0, 0x7e0, 0xf800]
            guest('FLIP', 15)
            text = (volume / 'FLIPPACE.TXT').read_text()
            flip = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)\b', text)}
            assert flip['frames'] == 120 and flip['hz'] == 60
            assert all(math.isclose(flip[k], 2000, abs_tol=120) for k in ('ms', 'blanks'))
            print('Direct3D Execute samples and DirectDraw refresh OK', flip, flush=True)
        results = {}
        for name in args.only or CASES:
            row = guest(name, args.seconds)
            results[name] = row
            print(name, json.dumps(row), flush=True)
            (args.output / 'results.json').write_text(json.dumps({
                'cpu': args.cpu, 'seconds': args.seconds, 'uncapped': args.uncapped,
                'warmup_seconds': 2, 'cases': results}, indent=2) + '\n')
        if args.min_fps:
            assert all(row['fps'] >= args.min_fps for row in results.values()), 'below requested frame rate'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path, help='Chinese Windows 98 SE folder with DirectX 9.0c')
    parser.add_argument('--cpu', choices=('fex', 'unicorn'), default='fex')
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/results')
    parser.add_argument('--seconds', type=int, default=12, choices=range(5, 19))
    parser.add_argument('--min-fps', type=float)
    parser.add_argument('--only', choices=CASES, nargs='+')
    parser.add_argument('--uncapped', action='store_true')
    args = parser.parse_args()
    args.output = args.output.resolve()
    args.binary = args.binary.resolve()
    os.umask(0o077)
    run(args)
