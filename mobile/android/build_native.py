#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the tablet runtime with the iPad interpreter or an optional FEXCore."""
import argparse
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / 'build/android/arm64-v8a'
NDK = '28.2.13676358'
sys.path[:0] = [str(ROOT / 'ios'), str(ROOT / 'tools'), str(ROOT)]
from native_app import arm64_table, sources
from dependencies import prepare, write
from tci_variants import archives
from unicorn_dependencies import ensure


def escape(value):
    return str(value).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')


def command(path):
    return shlex.quote(str(path)).replace('$', '$$')


def build(ndk, variant, jobs, archive_only, trial=False):
    prebuilt = ndk / 'toolchains/llvm/prebuilt'
    bins = [p / 'bin' for p in prebuilt.glob('*') if (p / 'bin/clang').exists()]
    if len(bins) != 1:
        raise SystemExit(f'Expected a single NDK toolchain in {prebuilt}')
    tools = bins[0]
    cc, cxx = command(tools / 'clang'), command(tools / 'clang++')
    ninja = shutil.which('ninja') or str(ndk.parents[1] / 'cmake/3.22.1/bin/ninja')
    OUT.mkdir(parents=True, exist_ok=True)
    os.chdir(OUT)
    ensure('unicorn')
    arm64_table()
    target = '--target=aarch64-linux-android28'
    common = [target, '-O2', '-DNDEBUG', '-fPIC', '-fvisibility=hidden',
              '-fno-omit-frame-pointer', '-ffunction-sections', '-fdata-sections',
              f'-ffile-prefix-map={ROOT}=.', '-gline-tables-only']
    cpp = ['-std=c++17', '-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE',
           '-DNEO98_MOBILE', '-I' + str(ROOT / 'tools'), '-I' + str(ROOT / 'src'),
           '-I' + str(ROOT / 'mobile/core'), '-I' + str(ROOT / 'mobile/runtime')]
    rules = [
        'rule compile', '  command = $cc $flags -MMD -MF $out.d -c $in -o $out',
        '  depfile = $out.d', '  deps = gcc', '  description = CXX $out',
        'rule archive', f'  command = {command(tools / "llvm-ar")} rcsD $out.tmp $in && mv $out.tmp $out',
        '  description = AR $out',
        'rule shared', f'  command = {cxx} {target} -shared -static-libstdc++ -o $out $in '
        '-Wl,-soname,libneo98.so,--gc-sections,--no-undefined,-z,max-page-size=16384 '
        '-landroid -laaudio -llog -ldl -lz -lm -latomic -lvulkan',
        '  description = LINK $out',
    ]
    objects, inputs, adapters = [], {}, []

    def compile_one(source, group, options, implicit=()):
        if variant == 'fex' and source.name == 'GuestBridge.cpp':
            options = [*options, '-DNEO98_ANDROID_FEX=1']
        if trial and source.name in ('Mobile.cpp', 'Host.cpp', 'GuestBridge.cpp', 'host_fex_cpu.cpp',
                                     'AndroidMedia.cpp', 'x86_ddraw_driver.cpp', 'x86_ddhal.cpp', 'host_vulkan.cpp'):
            options = [*options, '-DNEO98_ANDROID_TRIAL=1']
        output = f'{group}/{group}-{source.name}.o'
        compiler = cxx if source.suffix in ('.cc', '.cpp') else cc
        flags = shlex.join(common + options).replace('$', '$$')
        if group == 'android':
            adapters.append(output)
        else:
            if output in objects:
                raise ValueError(f'Duplicate object {output}')
            objects.append(output)
        if ((group == 'uc' and source.name == 'cacheinfo.c') or
            (group == 'x86' and source.name in ('tci.c', 'tcg.c', 'tcg-op.c', 'translate.c',
                                                'translator.c', 'exec.c', 'memory.c'))):
            inputs[source.name] = (source, output, flags)
        dependencies = ' | ' + ' '.join(escape(path) for path in implicit) if implicit else ''
        rules.extend([f'build {output}: compile {escape(source)}{dependencies}',
                      f'  cc = {compiler}', f'  flags = {flags}'])

    compile_one(ROOT / 'src/fiber_aarch64.S', 'runtime', [])
    for name in sources:
        if name != 'x86_state_fields':
            compile_one(ROOT / f'src/{name}.cpp', 'runtime', cpp)
    prepare(compile_one, cpp, OUT, 'android')
    rules.append('build libNeo98Core.a: archive ' + ' '.join(objects))
    rules.extend(archives(OUT, inputs, objects, profile=False, arm64=True, paths=True, tuned=True, cc=cc))
    # FEX handles 32-bit processes. Retain the interpreter for 16-bit code
    # and for devices outside the validated FEX host profile.
    interpreter = 'reuse' if variant == 'fex' else variant
    library = 'libNeo98Core.a' if interpreter == 'default' else f'tci-lab/libNeo98-{interpreter}.a'
    extra = []
    if not archive_only:
        from build_vulkan_shaders import generate
        from mobile.android import build_glslang
        glslc = ndk / 'shader-tools' / tools.parent.name / 'glslc'
        if not glslc.is_file():
            raise FileNotFoundError(f'Vulkan shader compiler is missing: {glslc}')
        header = generate(compiler=str(glslc), android=True, glslc=True)
        shader_cpp = cpp + [f'-DNEO98_VULKAN_SHADERS_HEADER="{header}"']
        extra.extend(escape(path) for path in build_glslang.libraries(ndk, jobs))
        compile_one(ROOT / 'tools/host_vulkan.cpp', 'android', shader_cpp, implicit=[header])
        compile_one(ROOT / 'tools/vulkan_program.cpp', 'android', shader_cpp + build_glslang.compile_flags(ndk),
                    implicit=[header])
        compile_one(ROOT / 'src/d3d_shader_msl.cpp', 'android', cpp)
        for name in ['AndroidMedia.cpp', 'GuestBridge.cpp', 'PackageBridge.cpp']:
            compile_one(HERE / 'native' / name, 'android', cpp)
        if variant == 'fex':
            import build_fex
            extra += [escape(p) for p in build_fex.libraries(ndk, min(jobs, 4))]
            # Link the provider directly so the static backend registration
            # cannot be discarded when there are no direct symbol references.
            compile_one(ROOT / 'tools/host_fex_cpu.cpp', 'android', cpp + build_fex.compile_flags())
    product = '../jniLibs/arm64-v8a/libneo98.so'
    rules.append(f'build {product}: shared ' + ' '.join(adapters + [library] + extra))
    write(OUT / 'build.ninja', '\n'.join(rules) + '\n')
    subprocess.run([ninja, '-j', str(jobs), '-k', '12', library if archive_only else product], check=True)
    if interpreter != 'default':
        # The largest possible threaded displacement is bounded by the text section.
        obj = f'tci-lab/{interpreter}.c.o'
        layout = subprocess.check_output([tools / 'llvm-size', '-A', obj], text=True)
        code_size = sum(int(n) for n in re.findall(r'^\.text\S*\s+(\d+)\s+', layout, re.M))
        if not 0 < code_size <= 32768:
            raise RuntimeError(f'TCI handler range check failed ({code_size} bytes)')
        print(f'{interpreter} interpreter code verified ({code_size} bytes), engine={variant}')


if __name__ == '__main__':
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT') or
               Path.home() / 'Library/Android/sdk')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ndk', type=Path, default=Path(os.environ.get('ANDROID_NDK_HOME') or sdk / 'ndk' / NDK))
    parser.add_argument('--variant', choices=['default', 'tuned', 'reuse', 'fex'], default='reuse')
    parser.add_argument('--archive-only', action='store_true')
    parser.add_argument('--trial', action='store_true', help='Instrument the dedicated emulator benchmark')
    parser.add_argument('-j', '--jobs', type=int, default=5)
    args = parser.parse_args()
    build(args.ndk.resolve(), args.variant, args.jobs, args.archive_only, args.trial)
