#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build only the NDK's glslang frontend and SPIR-V emitter for Android."""
import argparse
import fcntl
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/android/glslang'
NDK = '28.2.13676358'
LIBRARIES = ('SPIRV', 'glslang', 'OGLCompiler', 'OSDependent')


def source(ndk):
    return Path(ndk) / 'sources/third_party/shaderc/third_party/glslang'


def compile_flags(ndk):
    # Match the NDK glslang module's public ABI.
    return ['-I' + str(source(ndk)), '-I' + str(OUT / 'obj/local/arm64-v8a/include'),
            '-DENABLE_HLSL', '-DAMD_EXTENSIONS', '-DNV_EXTENSIONS',
            '-DGLSLANG_OSINCLUDE_UNIX', '-fno-rtti']


def archives():
    return [OUT / f'obj/local/arm64-v8a/lib{name}.a' for name in LIBRARIES]


def libraries(ndk, jobs=4):
    ndk = Path(ndk).resolve()
    if jobs < 1:
        raise ValueError('jobs must be positive')
    makefile = source(ndk) / 'Android.mk'
    if not makefile.is_file():
        raise FileNotFoundError(f'NDK glslang source is missing: {makefile}')
    OUT.mkdir(parents=True, exist_ok=True)
    with (OUT / 'build.lock').open('w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        # Avoid the top-level shaderc combined archive and its optimizer.
        subprocess.run([ndk / 'ndk-build', f'-j{min(4, jobs)}', 'NDK_PROJECT_PATH=null',
                        f'APP_BUILD_SCRIPT={makefile}', 'APP_ABI=arm64-v8a',
                        'APP_PLATFORM=android-28', 'APP_STL=c++_static',
                        f'NDK_OUT={OUT / "obj"}', f'NDK_LIBS_OUT={OUT / "libs"}',
                        'APP_CPPFLAGS=-Wno-error -fvisibility=hidden -ffunction-sections '
                        f'-fdata-sections -ffile-prefix-map={ndk}=ndk', *LIBRARIES],
                       cwd=OUT, check=True)
        if not all(path.is_file() for path in archives()):
            raise RuntimeError('Missing glslang runtime libraries')
    return archives()


if __name__ == '__main__':
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
               Path.home() / 'Library/Android/sdk')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=Path(os.environ.get('ANDROID_NDK_HOME') or sdk / 'ndk' / NDK))
    parser.add_argument('-j', '--jobs', type=int, default=4)
    args = parser.parse_args()
    print(*libraries(args.ndk, args.jobs))
