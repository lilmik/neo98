#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Collect license text from the pinned sources used by the Android build."""
import argparse
from pathlib import Path
import shutil
import tarfile

ROOT = Path(__file__).resolve().parents[2]
DEPS = ROOT / 'build/android/arm64-v8a'


def collect(ndk, flutter, output):
    output.mkdir(parents=True, exist_ok=True)
    for source in (ROOT / 'COPYING', ROOT / 'mobile/THIRD_PARTY.md'):
        shutil.copyfile(source, output / source.name)
    for mask in ('DOSBox-Pure-*', 'Unicorn-*', 'FEX-*', 'LLVM-*', 'SoftFloat.txt',
                 'glslang-LICENSE.txt', 'stb-LICENSE.txt'):
        for source in (ROOT / 'LICENSES').glob(mask):
            shutil.copyfile(source, output / source.name)
    shutil.copyfile(flutter / 'LICENSE', output / 'Flutter.txt')
    shutil.copyfile(DEPS / 'freetype-VER-2-14-1/docs/FTL.TXT', output / 'FreeType.txt')
    header = (DEPS / 'zlib-1.3.1/contrib/minizip/unzip.h').read_bytes()
    (output / 'Minizip.txt').write_bytes(header[:header.index(b'*/') + 2] + b'\n')
    with tarfile.open(ROOT / 'build/ios/downloads/zlib-1.3.1.tar.gz') as source:
        (output / 'zlib.txt').write_bytes(source.extractfile('zlib-1.3.1/LICENSE').read())
    for name in ('NOTICE', 'NOTICE.toolchain'):
        shutil.copyfile(ndk / name, output / ('NDK-' + name + '.txt'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('ndk', 'flutter', 'output'):
        parser.add_argument('--' + key, type=Path, required=True)
    flags = parser.parse_args()
    collect(flags.ndk, flags.flutter, flags.output)
