#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the NDK's Shaderc sources as a static Android arm64 API 28 library."""
import argparse
import fcntl
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / 'build/android/shaderc'
NDK = '28.2.13676358'


def default_ndk():
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
               Path.home() / 'Library/Android/sdk')
    return Path(os.environ.get('ANDROID_NDK_HOME') or sdk / 'ndk' / NDK)


def configuration(ndk):
    source = ndk / 'sources/third_party/shaderc'
    return [str(ndk / 'ndk-build'), 'NDK_PROJECT_PATH=null',
            f'APP_BUILD_SCRIPT={source / "Android.mk"}',
            'APP_ABI=arm64-v8a', 'APP_PLATFORM=android-28', 'APP_STL=c++_static',
            f'NDK_OUT={OUT / "obj"}', f'NDK_LIBS_OUT={OUT / "libs"}',
            'APP_CPPFLAGS=-Wno-error -fvisibility=hidden -ffunction-sections -fdata-sections',
            'libshaderc_combined']


def library(ndk, jobs=4):
    ndk = Path(ndk).resolve()
    if jobs < 1:
        raise ValueError('jobs must be positive')
    if not (ndk / 'sources/third_party/shaderc/Android.mk').is_file():
        raise FileNotFoundError(f'Shaderc source is missing from Android NDK {ndk}')
    arguments = configuration(ndk)
    identity = (ndk / 'source.properties').read_text() + '\n'.join(arguments) + '\n'
    OUT.mkdir(parents=True, exist_ok=True)
    stamp = OUT / 'configuration.txt'
    result = OUT / 'obj/local/arm64-v8a/libshaderc_combined.a'
    with (OUT / 'build.lock').open('w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if not stamp.is_file() or stamp.read_text() != identity:
            for name in ('obj', 'libs', 'include'):
                if (OUT / name).exists():
                    shutil.rmtree(OUT / name)
            stamp.write_text(identity)
        # The NDK's own dependency graph handles incremental builds and creates
        # the combined archive and public headers entirely inside OUT.
        subprocess.run([arguments[0], f'-j{min(jobs, 4)}', *arguments[1:]],
                       cwd=OUT, check=True)
        if not result.is_file() or not (OUT / 'include/shaderc/shaderc.h').is_file():
            raise RuntimeError(f'Shaderc did not produce its combined archive and headers in {OUT}')
    return result


def compile_flags():
    return ['-I' + str(OUT / 'include')]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=default_ndk())
    parser.add_argument('-j', '--jobs', type=int, default=4)
    args = parser.parse_args()
    print(library(args.ndk, args.jobs))
