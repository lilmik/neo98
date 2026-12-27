#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise DirectShow, MCI and both installed media players using local test patterns."""
import argparse
from array import array
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment, win98_c
import test_directshow_mpeg_host as reference


def first_bars(path, width):
    pixels = subprocess.check_output([*reference.FFMPEG, '-i', path, '-frames:v', '1',
                                      '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'])
    codes = []
    for bar in range(8):
        center = (2 * bar + 1) * width // 16
        sample = [3 * (y * width + x) for y in range(6, 10) for x in range(center-2, center+2)]
        codes.append(sum(4 >> i for i in range(3) if sum(pixels[j+i] for j in sample) > 128 * len(sample)))
    return ','.join(map(str, codes))


def sound(path):
    # Count 100 ms slices with the 440 Hz reference tone on the left channel.
    samples = array('h', path.read_bytes())[::2]
    count = 0
    for i in range(0, len(samples)-4410, 4410):
        a = samples[i:i+4410]
        if max(a) > 200 and 43 <= sum(x < 0 <= y for x, y in zip(a, a[1:])) <= 45:
            count += 1
    return count


def graph(volume, files, depth):
    got = {}
    for name in ('QTZVXD', 'DSHOW'):
        path = win98_c.path('C:\\' + name + '\\RESULT.TXT', volume)
        assert path is not None
        rows = path.read_text(encoding='gbk').splitlines()
        if name == 'DSHOW':
            assert rows[-1] == 'MEASURE_DONE'
        got.update(s.split('=', 1) for s in rows if '=' in s)
    expected = dict(reference.WITH_SOUND.get(s, s).split('=', 1) for s in reference.WINDOWS98 if '=' in s)
    expected['depth'] = str(depth)
    quality = {}
    for name, film in reference.NAMES.items():
        width = int(expected[name+' size'].split(',')[0])
        if depth == 32:
            expected[name+' bars'] = first_bars(files / film, width)
        drawn, dropped, elapsed = map(int, got.pop(name+' quality').split(','))
        total = 30 if name == 'cinepak' else 60
        assert drawn >= total-3 and dropped <= 2 and 1600 < elapsed < 2550, (depth, name, drawn, dropped, elapsed)
        quality[name] = dict(drawn=drawn, dropped=dropped, elapsed_ms=elapsed)
    assert set(got) == set(expected)
    for key, value in expected.items():
        # The two renderers may enumerate in either order on the DX9 drive.
        if key.endswith(' filters'):
            assert sorted(got[key].split('|')) == sorted(value.split('|')), (depth, key, got[key])
        else:
            assert got[key] == value, (depth, key, got[key], value)
    return quality


def screen(file):
    raw = subprocess.check_output(['pngtopnm', file], stderr=subprocess.DEVNULL)
    magic, size, peak, data = raw.split(b'\n', 3)
    assert (magic, size, peak) == (b'P6', b'1024 768', b'255')
    return data


def run(args):
    subprocess.run(['bash', 'arm64-linux/build-media.sh'], cwd=ROOT, check=True)
    exe = args.binary.resolve(strict=True)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    results = {}
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        clips = base / 'clips'
        clips.mkdir()
        reference.films(clips)
        args_long = [v.replace('duration=2', 'duration=9') for v in reference.FILMS['BOTH.MPG']]
        subprocess.run([*reference.FFMPEG, *args_long, clips / 'LONG.MPG'], check=True)
        for name in ('8', '32', 'wmp', 'mci'):
            work = base / name
            work.mkdir()
            c = work / 'c'
            clone(args.root.resolve(), c)
            folder = c / 'DSHOW'
            shutil.copytree(clips, folder)
            tap = work / 'audio.raw'
            env = dict(environment(c, args.cpu), SDL_VIDEODRIVER='x11', NEO98_GPU='vulkan',
                       NEO98_APP_MODE='1', NEO98_AUDIO_TAP=str(tap), NEO98_HOST_DEADLINE='86')
            if name.isdecimal():
                for file in ('DSHOW.EXE', 'QTZVXD.EXE'):
                    shutil.copyfile(ROOT / 'build/check/media-guest' / file, folder / file)
                program = r'C:\DSHOW\DSHOW.EXE'
                command = 'DSHOW.EXE 8' if name == '8' else 'DSHOW.EXE'
                steps = f'0:waitfile={folder}/DONE.TXT;1:menu=quit'
            else:
                early, late = out / (name+'-first.png'), out / (name+'.png')
                for path in (early, late):
                    path.unlink(missing_ok=True)
                if name == 'wmp':
                    program = r'C:\Program Files\Windows Media Player\MPLAYER2.EXE'
                    command = '"' + program + r'" /play C:\DSHOW\LONG.MPG'
                    steps = f'0:wait=Media Player 2;2.5:tops=1;3:shot={early};6:shot={late};7:menu=quit'
                else:
                    program = r'C:\WINDOWS\MPLAYER.EXE'
                    command = r'MPLAYER.EXE /play C:\DSHOW\CINEPAK.AVI'
                    # Fresh DX9 copies ask to repair MCI settings at first run.
                    # Enter accepts this only inside the temporary machine.
                    steps = (f'1:key=0d;1.1:wait=MPlayer;1.6:tops=1;1.75:shot={early};'
                             f'2.42:shot={late};4.5:menu=quit')
            cmd = [exe, '--drive-c', c, '--desktop', '1024x768', '--offline', '--no-microphone',
                   '--no-seamless', '--crash-report-dir', work / 'reports', '--time-limit', '80',
                   '--exe', program, '--command', command]
            p = subprocess.run(cmd, cwd=work, env=dict(env, NEO98_HOST_INPUT=steps),
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=-2, timeout=102)
            assert not p.returncode and b'CPU engine=' + args.cpu.encode() in p.stdout, (name, p.returncode)
            assert not any(b in p.stdout for b in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed'))
            assert b'NEO98 AUDIO driver=dummy rate=44100 channels=2' in p.stdout
            tones = sound(tap)
            if name.isdecimal():
                assert tones >= 45, (name, tones)
                results[name] = graph(c, folder, int(name))
            else:
                assert (b'class=Media Player 2' if name == 'wmp' else b'class=MPlayer') in p.stdout
                a, b = screen(early), screen(late)
                changes = sum(x != y for x, y in zip(a, b))
                for image in (a, b):
                    # Eight saturated bars and the moving clock of testsrc.
                    channels = zip(image[::12], image[1::12], image[2::12])
                    primaries = [0, 0, 0]
                    for pixel in channels:
                        i = pixel.index(max(pixel))
                        if pixel[i] > 205 and pixel[(i+1)%3] < 60 and pixel[(i+2)%3] < 60:
                            primaries[i] += 1
                    assert min(primaries) > 700, primaries
                assert changes > 10000 and tones >= (32 if name == 'wmp' else 12), (name, changes, tones)
                results[name] = dict(changed_channels=changes, tone_windows=tones)
            print(name, results[name], flush=True)
    (out / 'results.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/media')
    parser.add_argument('--cpu', choices=('fex', 'unicorn'), default='fex')
    run(parser.parse_args())
