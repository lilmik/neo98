#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Link the standalone Android FEX CPU correctness fixtures from a native build.

Prerequisite: completed mobile/android/build_native.py --variant fex build.
No dependencies are fetched and no devices are accessed.

The resulting PIE executables go in build/android/cpu-checks. Use the
companion run_cpu_checks.py on the dedicated AVD. Keep NEO98_CPU unset
to test backend selection. image-data takes two arguments: a
mode (0..6 or 10..17) and dual (0 or 1). It skips with status 77 on 4 KiB.
switch is Linux x86-64 native-specific and is not included. The host-pages
fixture tests FEXCore directly. The fallback fixture injects two failures
only in the standalone test process, never in the Android application.
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / 'build/android/cpu-checks'
NATIVE = ROOT / 'build/android/arm64-v8a'
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE.parent))
import build_fex
from check_apk import elf_load_segments

CHECKS = (
    'dual-unmap', 'ring-alias', 'page-rights', 'mixed-page', 'code-flush',
    'code-release', 'image-data', 'self-patch', 'reserved-opcodes',
    'segment-load', 'bound', 'nested-run',
)
FIXTURES = ('host-pages', 'fallback', 'video-mapping', *CHECKS)


def binary_name(check: str) -> str:
    return 'host_pages' if check == 'host-pages' else 'test-cpu-' + check


def toolchain(ndk: Path) -> Path:
    bins = [path / 'bin' for path in (ndk / 'toolchains/llvm/prebuilt').glob('*')
            if (path / 'bin/clang++').is_file()]
    if len(bins) != 1:
        raise SystemExit(f'Expected a single NDK LLVM toolchain in {ndk}')
    return bins[0]


def link_inputs(check: str) -> list[Path]:
    inputs = [build_fex.BUILD / name for name in build_fex.LIBRARIES]
    if check != 'host-pages':
        # Keep the backend object outside the archive so its registration runs.
        inputs[:0] = [NATIVE / 'android/android-host_fex_cpu.cpp.o',
                      NATIVE / 'tci-lab/libNeo98-reuse.a']
    missing = [str(path) for path in inputs if not path.is_file()]
    if missing:
        raise SystemExit('Missing native FEX build inputs:\n' + '\n'.join(missing))
    return inputs


def verify_pie(path: Path, tools: Path) -> int:
    data = path.read_bytes()
    loads = elf_load_segments(data, path.name)
    if struct.unpack_from('<H', data, 16)[0] != 3:
        raise RuntimeError(f'{path.name}: expected ET_DYN PIE')
    phoff, = struct.unpack_from('<Q', data, 32)
    size, count = struct.unpack_from('<HH', data, 54)
    if not any(struct.unpack_from('<I', data, phoff + index * size)[0] == 3
               for index in range(count)):
        raise RuntimeError(f'{path.name}: missing PT_INTERP')
    dynamic = subprocess.check_output([tools / 'llvm-readelf', '-d', path], text=True)
    if 'libc++_shared.so' in dynamic:
        raise RuntimeError(f'{path.name}: expected static C++ runtime')
    return loads


def build(check: str, tools: Path) -> None:
    flags = ['--target=aarch64-linux-android28', '-std=c++20', '-O2', '-UNDEBUG',
             '-fPIE', '-ffunction-sections', '-fdata-sections']
    binary = OUT / binary_name(check)
    if check == 'host-pages':
        source = HERE / 'test_host_pages.cpp'
        flags.extend(build_fex.compile_flags())
    elif check == 'fallback':
        source = HERE / 'test_cpu_fallback.cpp'
        flags.extend(['-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE', '-DNEO98_MOBILE',
                      '-Wl,--wrap=getauxval,--wrap=mmap'])
    else:
        source = (HERE / 'test_video_mapping.cpp' if check == 'video-mapping' else
                  ROOT / 'tools' / f'test_cpu_{check.replace("-", "_")}.cpp')
        flags.extend(['-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE', '-DNEO98_MOBILE',
                      '-include', str(HERE / 'cpu_check_android.h')])
        if check == 'image-data':
            flags.append('-DNEO98_CPU_CHECK_IMAGE_DATA')
    if not source.is_file():
        raise SystemExit(f'Missing test source: {source}')
    inputs = link_inputs(check)
    pending = binary.with_suffix('.tmp')
    try:
        subprocess.run([tools / 'clang++', *flags, source, *inputs,
                        '-pie', '-static-libstdc++',
                        '-Wl,--gc-sections,--strip-debug,--no-undefined,-z,max-page-size=16384',
                        '-landroid', '-llog', '-ldl', '-lz', '-lm', '-latomic',
                        '-o', pending], cwd=ROOT, check=True)
        count = verify_pie(pending, tools)
        pending.replace(binary)
    finally:
        pending.unlink(missing_ok=True)
    print(f'{binary.relative_to(ROOT)}: AArch64 PIE, {count} aligned PT_LOAD segments', flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=build_fex.default_ndk())
    parser.add_argument('--test', action='append', choices=FIXTURES,
                        help='Build only the named fixture (repeatable)')
    args = parser.parse_args()
    tools = toolchain(args.ndk.resolve())
    OUT.mkdir(parents=True, exist_ok=True)
    for check in args.test or FIXTURES:
        build(check, tools)


if __name__ == '__main__':
    main()
