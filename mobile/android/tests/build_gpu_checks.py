#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Link the device-side Vulkan checks with the completed Android native build.

Run the normal mobile/android/build_native.py build first. No dependencies
are fetched, no native app is built, and no devices are accessed here.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
NATIVE = ROOT / 'build/android/arm64-v8a/android'
OUT = ROOT / 'build/android/gpu-checks'
NDK_VERSION = '28.2.13676358'
GENERATED = ROOT / 'build/android/generated/vulkan_shaders.h'
sys.dont_write_bytecode = True
from check_apk import elf_load_segments
sys.path.insert(0, str(HERE.parent))
from build_glslang import archives as glslang_archives


def default_ndk() -> Path:
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
               Path.home() / 'Library/Android/sdk')
    return Path(os.environ.get('ANDROID_NDK_HOME') or sdk / 'ndk' / NDK_VERSION)


def toolchain(ndk: Path) -> Path:
    bins = [p / 'bin' for p in (ndk / 'toolchains/llvm/prebuilt').glob('*')
            if (p / 'bin/clang++').is_file()]
    if len(bins) != 1:
        raise SystemExit(f'Expected a single NDK LLVM toolchain in {ndk}')
    return bins[0]


def link_inputs() -> list[Path]:
    # Use the application's actual backend and shader compiler objects.
    inputs = {
        'host_vulkan.cpp': ('tools/host_vulkan.cpp', 'tools/host_vulkan.h', 'tools/vulkan_present.h',
                            'tools/vulkan_android.h', 'tools/vulkan_upload.h', 'tools/vulkan_texture.h',
                            'tools/vulkan_batch.h', 'tools/vulkan_fixed.h', 'tools/vulkan_vertex.h',
                            'tools/vulkan_inputs.h', 'tools/vulkan_depth.h', 'tools/vulkan_program.h',
                            'mobile/core/DisplayFrame.h', 'src/gpu_backend.h'),
        'vulkan_program.cpp': ('tools/vulkan_program.cpp', 'tools/vulkan_program.h', 'src/gpu_backend.h'),
        'd3d_shader_msl.cpp': ('src/d3d_shader_msl.cpp',),
    }
    objects = [NATIVE / f'android-{name}.o' for name in inputs]
    missing = [str(p) for p in [*objects, GENERATED, *glslang_archives()] if not p.is_file()]
    if missing:
        raise SystemExit('Missing native Vulkan build inputs:\n' + '\n'.join(missing))
    for obj, (name, files) in zip(objects, inputs.items()):
        dependencies = [ROOT / path for path in files]
        if name != 'd3d_shader_msl.cpp':
            dependencies.append(GENERATED)
        if any(p.stat().st_mtime_ns > obj.stat().st_mtime_ns for p in dependencies):
            raise SystemExit(f'Stale native object: {obj}. Run mobile/android/build_native.py first.')
    return [*objects, *glslang_archives()]


def verify_shaders(tools: Path) -> None:
    # Validate the actual words linked into the app. A shader using the
    # optional capability can compile cleanly yet fail on a mobile device.
    blocks = re.findall(r'static const unsigned Vulkan_(\w+)\[\] = \{([^}]+)\};', GENERATED.read_text())
    modules = dict(blocks)
    if not {'android_vertex', 'android_texture_frag', 'android_ram_frag', 'vert', 'frag'} <= modules.keys():
        raise RuntimeError('Missing Android SPIR-V modules')
    for name, data in blocks:
        words = [int(w, 16) for w in re.findall(r'0x[0-9a-fA-F]+', data)]
        binary = struct.pack(f'<{len(words)}I', *words)
        subprocess.run([tools / 'spirv-val', '--target-env', 'vulkan1.0', '-'], input=binary, check=True)
        if name.startswith('fragment_clip_'):
            asm = subprocess.check_output([tools / 'spirv-dis', '-'], input=binary)
            if b'OpCapability ClipDistance' in asm:
                raise RuntimeError(f'{name} requires hardware clip distances')
        elif not name.startswith(('present_', 'blit_', 'android_texture_', 'android_ram_')):
            if 'fragment_clip_' + name not in modules:
                raise RuntimeError(f'{name} missing fragment clipping variant')
    print(f'{len(blocks)} Vulkan 1.0 SPIR-V modules verified')


def verify_pie(path: Path, tools: Path) -> int:
    data = path.read_bytes()
    loads = elf_load_segments(data, path.name)
    if struct.unpack_from('<H', data, 16)[0] != 3:
        raise RuntimeError(f'{path.name}: expected ET_DYN PIE')
    phoff, = struct.unpack_from('<Q', data, 32)
    size, count = struct.unpack_from('<HH', data, 54)
    if not any(struct.unpack_from('<I', data, phoff + i * size)[0] == 3 for i in range(count)):
        raise RuntimeError(f'{path.name}: missing PT_INTERP')
    dynamic = subprocess.check_output([tools / 'llvm-readelf', '-d', path], text=True)
    if 'libc++_shared.so' in dynamic:
        raise RuntimeError(f'{path.name}: expected static C++ runtime')
    return loads


def build(name: str, source: Path, inputs: list[Path], tools: Path) -> None:
    binary = OUT / name
    pending = binary.with_suffix('.tmp')
    try:
        subprocess.run([tools / 'clang++', '--target=aarch64-linux-android28', '-std=c++17', '-O2',
                        '-UNDEBUG', '-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE', '-DNEO98_MOBILE',
                        '-fPIE', '-ffunction-sections', '-fdata-sections', source, *inputs,
                        '-pie', '-static-libstdc++', '-Wl,--gc-sections,--strip-debug,--no-undefined,-z,max-page-size=16384',
                        '-landroid', '-lmediandk', '-lvulkan', '-llog', '-ldl', '-lz', '-lm', '-latomic',
                        '-o', pending], cwd=ROOT, check=True)
        count = verify_pie(pending, tools)
        pending.replace(binary)
    finally:
        pending.unlink(missing_ok=True)
    print(f'{binary.relative_to(ROOT)}: AArch64 PIE, {count} 16KiB-aligned PT_LOAD segments', flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=default_ndk())
    args = parser.parse_args()
    tools = toolchain(args.ndk.resolve())
    inputs = link_inputs()
    verify_shaders(args.ndk / 'shader-tools' / tools.parent.name)
    OUT.mkdir(parents=True, exist_ok=True)
    build('test-android-present', HERE / 'test_android_present.cpp', inputs, tools)
    build('test-android-upload', HERE / 'test_android_upload.cpp', inputs, tools)
    build('test-android-session', HERE / 'test_android_session.cpp', inputs, tools)
    build('test-android-batch', HERE / 'test_android_batch.cpp', inputs, tools)
    build('test-android-vertex', HERE / 'test_android_vertex.cpp', inputs, tools)
    build('test-android-target', HERE / 'test_android_target.cpp', inputs, tools)
    build('test-vulkan', ROOT / 'tools/test_vulkan.cpp', inputs, tools)


if __name__ == '__main__':
    main()
