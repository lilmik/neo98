#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Cross-compile the pinned Neo98 FEXCore as Android arm64 API 28 static libraries.

Check the shared archive cache against fex/dependencies.json, fetching missing
sources if needed, then extract a separate copy into build/android/fex/src.
It never uses host objects. Run: python3 mobile/android/build_fex.py [-j 3] [--force]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / 'build/android/fex'
SOURCE = OUT / 'src'
BUILD = OUT / 'build'
PINS = ROOT / 'fex/dependencies.json'
PATCHES = ROOT / 'fex/patches'
COMPAT = HERE / 'fex-compat'
NDK = '28.2.13676358'
LIBRARIES = [
    'FEXCore/Source/libFEXCore.a',
    'FEXCore/Source/libFEXCore_Base.a',
    'FEXCore/Source/libJemallocDummy.a',
    'External/fmt/libfmt.a',
    'External/xxhash/cmake_unofficial/libxxhash.a',
    'External/SoftFloat-3e/libsoftfloat_3e.a',
    'External/cephes/libcephes_128bit.a',
    'External/tiny-json/libtiny-json.a',
]

# Reuse the pinned downloader and extraction helper, never the host compiler,
# object files or build stamps.
sys.path.insert(0, str(ROOT / 'tools'))
from build_fex_host import download, unpack


def default_ndk():
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT')
               or Path.home() / 'Library/Android/sdk')
    return Path(os.environ.get('ANDROID_NDK_HOME') or sdk / 'ndk' / NDK)


def prelude_flags():
    return ['-include', str(COMPAT / 'fex_android_prelude.h')]


def include_directories():
    return [SOURCE / 'FEXCore/include', BUILD / 'include', BUILD / 'FEXCore/include',
            SOURCE / 'External/fmt/include', SOURCE / 'FEXHeaderUtils',
            SOURCE / 'External/unordered_dense/include']


def compile_flags():
    """Additional flags for Android C++ code including FEXCore headers."""
    return ['-std=gnu++20', '-DARCHITECTURE_arm64=1', '-DFEX_DISABLE_TELEMETRY=1',
            *prelude_flags(), *[f'-I{path}' for path in include_directories()]]


def cmake_arguments(ndk):
    revision = json.loads(PINS.read_text())['fex']['revision']
    return ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
            f'-DCMAKE_TOOLCHAIN_FILE={ndk / "build/cmake/android.toolchain.cmake"}',
            '-DANDROID_ABI=arm64-v8a', '-DANDROID_PLATFORM=android-28',
            '-DANDROID_STL=c++_static',
            '-DBUILD_TESTING=OFF', '-DBUILD_THUNKS=OFF', '-DBUILD_FEXCONFIG=OFF',
            '-DBUILD_FEX_LINUX_TESTS=OFF', '-DBUILD_STEAM_SUPPORT=OFF',
            '-DENABLE_FEX_ALLOCATOR=OFF', '-DENABLE_JEMALLOC_GLIBC_ALLOC=OFF',
            '-DENABLE_ASSERTIONS=OFF', '-DENABLE_GDB_SYMBOLS=OFF',
            '-DENABLE_OFFLINE_TELEMETRY=OFF', '-DENABLE_VIXL_DISASSEMBLER=OFF',
            '-DENABLE_VIXL_SIMULATOR=OFF', '-DENABLE_CCACHE=OFF', '-DENABLE_LTO=OFF',
            '-DCMAKE_DISABLE_FIND_PACKAGE_fmt=ON', '-DCMAKE_DISABLE_FIND_PACKAGE_xxhash=ON',
            '-DCMAKE_DISABLE_FIND_PACKAGE_range-v3=ON',
            '-DCMAKE_DISABLE_FIND_PACKAGE_unordered_dense=ON',
            '-DTUNE_CPU=none', '-DTUNE_ARCH=generic',
            '-DOVERRIDE_VERSION=FEX-NEO98', f'-DOVERRIDE_HASH={revision}',
            f'-DCMAKE_CXX_FLAGS={shlex.join(prelude_flags())}']


def patches():
    return sorted(PATCHES.glob('*.patch')) + sorted(COMPAT.glob('*.patch'))


def identity(files, additional=()):
    digest = hashlib.sha256()
    for path in files:
        digest.update(str(path.relative_to(ROOT)).encode())
        digest.update(path.read_bytes())
    for value in additional:
        digest.update(str(value).encode())
        digest.update(b'\0')
    return digest.hexdigest()


def prepare_source():
    pins = json.loads(PINS.read_text())
    # Share the host builder's pinned download cache. Its downloader verifies
    # each archive before returning and skips the network for valid cache hits.
    archives = {name: download(name, pin) for name, pin in pins.items()}
    if SOURCE.exists():
        shutil.rmtree(SOURCE)
    for name, pin in pins.items():
        unpack(archives[name], SOURCE / pin['path'])
    for patch in patches():
        subprocess.run(['patch', '-p1', '--forward', '--silent', '-i', str(patch)],
                       cwd=SOURCE, check=True)


def libraries(ndk=None, jobs=3, force=False):
    """Build if needed; return Android archive paths in static link order."""
    ndk = Path(ndk or default_ndk()).resolve()
    if not (ndk / 'build/cmake/android.toolchain.cmake').is_file():
        raise FileNotFoundError(f'Invalid Android NDK: {ndk}')
    if jobs < 1:
        raise ValueError('jobs must be positive')
    OUT.mkdir(parents=True, exist_ok=True)
    arguments = cmake_arguments(ndk)
    source_identity = identity([PINS, *patches()])
    build_identity = identity([Path(__file__).resolve(), *sorted(COMPAT.glob('*.h'))],
                              [source_identity, *arguments, (ndk / 'source.properties').read_text()])
    source_stamp, build_stamp = OUT / 'source.stamp', OUT / 'build.stamp'
    result = [BUILD / path for path in LIBRARIES]
    source_ready = SOURCE.exists() and source_stamp.is_file() and source_stamp.read_text() == source_identity
    build_ready = build_stamp.is_file() and build_stamp.read_text() == build_identity
    if not force and source_ready and build_ready and all(path.is_file() for path in result):
        return result
    build_stamp.unlink(missing_ok=True)
    if force or not source_ready:
        source_stamp.unlink(missing_ok=True)
        prepare_source()
        source_stamp.write_text(source_identity)
        if BUILD.exists():
            shutil.rmtree(BUILD)
    if force or not build_ready or not (BUILD / 'build.ninja').exists():
        subprocess.run(['cmake', '-S', str(SOURCE), '-B', str(BUILD), *arguments], check=True)
    subprocess.run(['ninja', '-C', str(BUILD), f'-j{jobs}', *LIBRARIES], check=True)
    build_stamp.write_text(build_identity)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=default_ndk())
    parser.add_argument('-j', '--jobs', type=int, default=3)
    parser.add_argument('--force', action='store_true')
    args = parser.parse_args()
    for path in libraries(args.ndk, args.jobs, args.force):
        print(path)


if __name__ == '__main__':
    main()
