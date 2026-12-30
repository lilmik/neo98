#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Andreas Horvath
"""Compile the Vulkan rasterizer's GLSL into an include with SPIR-V words."""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def generate(output=None, compiler=None, *, android=False, glslc=False):
    default = 'build/android/generated/vulkan_shaders.h' if android else 'build/generated/vulkan_shaders.h'
    output = Path(output or ROOT / default)
    compiler = compiler or shutil.which('glslc' if glslc else 'glslangValidator')
    if not compiler and not glslc:
        local = ROOT / 'build/toolchain/usr/bin/glslangValidator'
        compiler = str(local) if local.is_file() else None
    if not compiler:
        raise RuntimeError('glslc is missing.' if glslc else
                           'glslangValidator is missing. Install glslang-tools to build Vulkan support.')
    scene = ('vert', 'clip_vert', 'frag', 'glide_vert', 'glide_frag', 'w_frag', 'flat_vert',
             'flat_frag', 'flat_w_frag')
    stages = scene + ('present_vert', 'present_frag', 'blit_frag')
    source_description = 'tools/shaders/linux_basic.*'
    if android:
        stages += ('android_texture_frag', 'android_ram_frag', 'android_vertex')
        # Some Android GPUs have no shaderClipDistance. Precompile the
        # matching vertex/fragment interfaces, leaving the main path intact.
        stages += tuple('fragment_clip_' + stage for stage in (*scene, 'android_vertex'))
        source_description = 'tools/shaders/{linux_*,android_*}'
    sections = [f'// Generated from {source_description} by build_vulkan_shaders.py.\n#pragma once\n']
    options = ['--target-env=vulkan1.0'] if glslc else ['-V', '--target-env', 'vulkan1.0']
    with tempfile.TemporaryDirectory() as directory:
        for symbol in stages:
            binary = Path(directory) / (symbol + '.spv')
            stage = symbol.removeprefix('fragment_clip_')
            name = ('android_vertex.vert' if stage == 'android_vertex' else
                    'android_present.frag' if stage.startswith('android_') else
                    'linux_present.' + stage[8:] if stage.startswith('present_') else
                    'linux_glide.' + stage[6:] if stage.startswith('glide_')
                    else 'linux_blit.frag' if stage == 'blit_frag'
                    else 'linux_clip.vert' if stage == 'clip_vert'
                    else 'linux_basic.' + stage.rsplit('_', 1)[-1])
            defines = ['-DNEO98_WBUFFER=1'] if stage in ('w_frag', 'flat_w_frag') else []
            if stage in ('frag', 'w_frag', 'flat_frag', 'flat_w_frag'):
                defines += ['-DNEO98_SPECIALIZE_FIXED=1']
            if stage.startswith('flat_'):
                defines += ['-DNEO98_FLAT=1']
            if stage == 'android_texture_frag':
                defines += ['-DNEO98_RESIDENT=1']
            if stage != symbol:
                defines += ['-DNEO98_FRAGMENT_CLIP=1']
            subprocess.run([compiler, *options, *defines,
                            str(ROOT / 'tools/shaders' / name), '-o', str(binary)], check=True,
                           capture_output=not android)
            data = binary.read_bytes()
            words = struct.unpack('<' + 'I' * (len(data) // 4), data)
            sections.append('static const unsigned Vulkan_' + symbol + '[] = {\n' +
                            '\n'.join(','.join(f'0x{w:08x}' for w in words[i:i + 8]) + ','
                                      for i in range(0, len(words), 8)) + '\n};\n')
    for symbol, name in (('frag', 'linux_basic.frag'), ('program_vert', 'linux_program.vert.glsl'),
                         ('program_helpers', 'linux_program_helpers.glsl'),
                         ('program_frag_main', 'linux_program_frag_main.glsl'),
                         ('program_vert_main', 'linux_program_vert_main.glsl')):
        source = (ROOT / 'tools/shaders' / name).read_text()
        sections.append(f'static const char Vulkan_{symbol}_source[] = R"NEO98({source})NEO98";\n')
    output.parent.mkdir(parents=True, exist_ok=True)
    text = '\n'.join(sections)
    if not output.exists() or output.read_text() != text:
        output.write_text(text)
    return output


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--compiler')
    parser.add_argument('--android', action='store_true', help='Include Android presentation shaders')
    parser.add_argument('--glslc', action='store_true', help='Use glslc instead of glslangValidator')
    args = parser.parse_args()
    generate(args.output, args.compiler, android=args.android, glslc=args.glslc)
