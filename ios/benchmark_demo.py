#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Profile the iPad demo on Apple silicon without starting a simulator or writing to the input drive."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from ipad_demo import metrics
from simulator import BUILD, ROOT, sha


def compile_demo():
    subprocess.run([sys.executable, 'ios/build_core.py', 'macosx', '--profile-demo', '-j', '3'],
                   cwd=ROOT, check=True)
    binary = BUILD / 'tests/benchmark_demo'
    binary.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-fobjc-arc', '-Wl,-dead_strip',
                    '-DNEO98_DEVICE_TESTING', '-Iios/runtime', 'ios/tests/benchmark_demo.mm',
                    BUILD / 'macosx/libNeo98Demo.a', '-lz', '-framework', 'CoreVideo',
                    '-framework', 'IOSurface', '-framework', 'CoreImage', '-framework', 'CoreGraphics',
                    '-framework', 'Metal', '-framework', 'Foundation', '-o', binary], cwd=ROOT, check=True)
    return binary


def measure(source, out, decode):
    demo = source / 'N98TEST/DEMO3D.EXE'
    if not demo.is_file() or not (source / 'WINDOWS/EXPLORER.EXE').is_file():
        raise ValueError('Supply the C directory of a Windows 98 system with --checks')
    if out == source or source in out.parents or out.exists():
        raise ValueError('Choose a new output directory outside the input drive')
    binary = compile_demo()
    out.mkdir(parents=True)
    env = dict(os.environ, NEO98_UNCAPPED='1', NEO98_CPU='unicorn')
    env.pop('NEO98_METAL_DECODE_DXT', None)
    if decode:
        env['NEO98_METAL_DECODE_DXT'] = '1'
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        drive = Path(tmp) / 'C'
        shutil.copytree(source, drive)
        journal = source.with_name(source.name + '.registry')
        if journal.is_file():
            shutil.copyfile(journal, drive.with_suffix('.registry'))
        subprocess.run([binary, '--disposable-copy', drive], cwd=out, env=env, check=True, timeout=120)
    report = dict(physical_ipad=False, runtime='macOS mobile interpreter', host_sha256=sha(binary),
                  demo_sha256=sha(demo), resolution=[1024, 768], detail=2, uncapped=True,
                  force_dxt_decode=decode, **metrics((out / 'profile.csv').read_bytes()))
    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))
    if (report['errors'] or report['copies'] or not report['resident'] or
            not report['tnl_primitives_per_present'] or not report['dxt_per_present']):
        raise ValueError('Check Metal rendering and display counters in profile.csv')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--drive', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--decode-dxt', action='store_true', help='force the non-BC Metal decoder')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        measure(args.drive.resolve(), args.out.resolve(), args.decode_dxt)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
