#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure the mobile Metal backend and, with a Win98 drive, guest DirectDraw blits."""
import argparse
import json
import os
from pathlib import Path
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile

from simulator import BUILD, ROOT, sha


def build(directory, drive):
    subprocess.run([sys.executable, 'ios/build_core.py', 'macosx', '-j', '3'], cwd=ROOT, check=True)
    for name in (['metal_draws', 'ddraw'] if drive else ['metal_draws']):
        subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fobjc-arc', '-O2', '-Wl,-dead_strip',
                        '-DNEO98_MOBILE', '-Itools', '-Isrc', '-Iios/runtime',
                        f'ios/tests/benchmark_{name}.mm', BUILD / 'macosx/libNeo98Core.a',
                        '-framework', 'Foundation', '-framework', 'CoreVideo', '-framework', 'CoreGraphics',
                        '-framework', 'Metal', '-framework', 'IOSurface', '-framework', 'ImageIO',
                        '-lz', '-o', directory / name], check=True, cwd=ROOT)
    if drive:
        subprocess.run(['i686-w64-mingw32-gcc', '-Os', '-march=i386', '-mfpmath=387', '-ffreestanding',
                        '-fno-stack-protector', '-nostdlib', '-mwindows', '-s',
                        '-Wl,--entry,_mainCRTStartup,--no-insert-timestamp,--subsystem,windows:4.0',
                        'ios/tests/benchmark_ddraw.c', '-o', directory / 'N98BLT.EXE',
                        '-lddraw', '-luser32', '-lkernel32'], cwd=ROOT, check=True)


def draws(binary):
    result = subprocess.check_output([binary], text=True, cwd=binary.parent, timeout=120)
    values = {}
    for line in result.splitlines():
        if not line.strip():
            continue
        name, *counters = line.split()
        if name in ('stable', 'changing', 'uniforms'):
            fields = dict(field.split('=', 1) for field in counters)
            if int(fields['draws']) != 1024:
                raise ValueError('Unexpected draw count')
            for counter in ('submit_us', 'cpu_us', 'including_readback_us'):
                values[f'{name}_{counter}'] = float(fields[counter])
        if name == 'sources':
            fields = dict(field.split('=', 1) for field in counters)
            textures = int(fields['textures'])
            if int(fields['writes']) != 1024 or textures not in (0, 64, 512, 2048):
                raise ValueError('Unexpected source lookup workload')
            values[f'write_checks_{textures}_textures_cpu_us'] = float(fields['cpu_us'])
    if len(values) != 13:
        raise ValueError('Missing Metal measurements')
    return values


def blits(binary, source):
    with tempfile.TemporaryDirectory(dir=binary.parent) as tmp:
        drive = Path(tmp) / 'C'
        # The app writes its registry journal alongside this disposable drive.
        shutil.copytree(source, drive)
        journal = source.with_name(source.name + '.registry')
        if journal.is_file():
            shutil.copyfile(journal, drive.with_suffix('.registry'))
        shutil.copyfile(binary.parent / 'N98BLT.EXE', drive / 'N98BLT.EXE')
        subprocess.run([binary, '--disposable-copy', drive], cwd=tmp, check=True,
                       env=dict(os.environ, NEO98_CPU='unicorn'), timeout=180)
        raw = (drive / 'N98BLT.DAT').read_bytes()
    if len(raw) != 56:
        raise ValueError('Incomplete DirectDraw result')
    frequency, count, *ticks = struct.unpack('<14I', raw)
    if not frequency or count != 128 or not all(ticks):
        raise ValueError('Invalid guest performance counters')
    keys = [f'{bpp}bpp_{op}_{area}_us' for bpp in (8, 16, 32) for op in ('copy', 'key')
            for area in ('32x32', '255x191')]
    return {key: tick * 1e6 / frequency / count for key, tick in zip(keys, ticks)}


def measure(source, out, repeat):
    if source:
        if not (source / 'WINDOWS/EXPLORER.EXE').is_file() or out == source or source in out.parents:
            raise ValueError('Choose a Win98 C directory and a separate output directory')
        if any(item.name.upper() in ('N98BLT.EXE', 'N98BLT.DAT') for item in source.iterdir()):
            raise ValueError('The test needs unused N98BLT.EXE and N98BLT.DAT paths on C')
    if repeat < 1:
        raise ValueError('Use at least one repetition')
    out.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        binaries = Path(tmp)
        build(binaries, source)
        report = dict(physical_ipad=False, runtime='macOS mobile core', repeats=repeat,
                      sha256={file.name: sha(file) for file in binaries.iterdir() if file.is_file()})
        for name in (['metal_draws', 'ddraw'] if source else ['metal_draws']):
            samples = [draws(binaries / name) if name == 'metal_draws' else blits(binaries / name, source)
                       for _ in range(repeat)]
            medians = {key: statistics.median(row[key] for row in samples) for key in samples[0]}
            report[name] = dict(medians=medians, samples=samples)
            print(name, json.dumps(medians, indent=2))
    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--drive', type=Path, help='Optional installed Win98 C directory for the DirectDraw test')
    parser.add_argument('--out', type=Path, required=True, help='New private output directory')
    parser.add_argument('--repeat', type=int, default=3)
    args = parser.parse_args()
    os.umask(0o077)
    try:
        measure(args.drive.resolve() if args.drive else None, args.out.resolve(), args.repeat)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
