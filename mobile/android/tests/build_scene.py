#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the standalone Win98 Direct3D 7 performance fixture with MinGW-w64."""
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / 'build/android/vk/N98GFX.EXE'


def main() -> None:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([
        'i686-w64-mingw32-gcc', '-std=c99', '-O2', '-Wall', '-Wextra',
        '-Wno-cast-function-type', '-ffreestanding', '-nostdlib',
        '-Wl,--entry,_mainCRTStartup,--subsystem,windows:4.0,--major-os-version,4,--minor-os-version,0',
        '-Wl,--disable-dynamicbase,--disable-nxcompat', '-s',
        HERE / 'tablet_scene.c', '-lkernel32', '-luser32', '-o', OUT,
    ], check=True)
    print(OUT.relative_to(ROOT))


if __name__ == '__main__':
    main()
