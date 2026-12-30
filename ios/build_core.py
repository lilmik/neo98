#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the Win98 runtime as a static library for Apple ARM64 targets."""
import argparse
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
OUT = ROOT / 'build' / 'ios'
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(0, str(ROOT))
from native_app import sources, arm64_table

TRIPLE = {'iphoneos': 'arm64-apple-ios16.0',
          'iphonesimulator': 'arm64-apple-ios16.0-simulator',
          'macosx': 'arm64-apple-macos14.0'}


def xcrun(sdk, *args):
    return subprocess.check_output(['xcrun', '--sdk', sdk, *args], text=True).strip()


def build(sdk, jobs=5, core_only=False, profile_demo=False, profile_system=False,
          tci_lab=False, tci_arm64=False, tci_paths=False, tci_tuned=False):
    tci_paths = tci_paths or tci_tuned
    tci_arm64 = tci_arm64 or tci_paths
    tci_lab = tci_lab or tci_arm64
    if tci_lab and (core_only or profile_demo or profile_system):
        raise ValueError('The TCI lab requires an uninstrumented full core')
    if (profile_demo or profile_system) and (sdk != 'macosx' or core_only or (profile_demo and profile_system)):
        raise ValueError('Choose one profiler and the full macosx mobile runtime')
    ios15 = sdk != 'macosx' and os.getenv('NEO98_IOS15') == 'YES'
    out = OUT / (sdk + ('-15' if ios15 else ''))
    out.mkdir(parents=True, exist_ok=True)
    os.chdir(out)
    from unicorn_dependencies import ensure
    ensure("unicorn")
    arm64_table()
    sysroot = xcrun(sdk, '--show-sdk-path')
    triple = TRIPLE[sdk].replace('ios16.0', 'ios15.0') if ios15 else TRIPLE[sdk]
    target = ['-target', triple, '-isysroot', sysroot]
    common = [*target, '-O2', '-DNDEBUG', '-fno-omit-frame-pointer',
              '-fvisibility=hidden', f'-ffile-prefix-map={ROOT}=.', '-gline-tables-only']
    cpp = ['-std=c++17', '-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE',
           '-DNEO98_MOBILE', '-I' + str(ROOT/'tools'), '-I' + str(ROOT/'src')]
    ninja = [
        'rule compile', '  command = $cc $flags -MMD -MF $out.d -c $in -o $out',
        '  depfile = $out.d', '  deps = gcc', '  description = $in',
        'rule archive', '  command = xcrun libtool -static -o $out $in',
        '  description = $out'
    ]
    def escape(path):
        return str(path).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')
    objects = []
    lab_inputs = {}
    device_tests = sdk in ('iphoneos', 'iphonesimulator') and os.getenv('NEO98_DEVICE_TESTS') == 'YES'
    def compile_one(src, group, options):
        if profile_system and group == 'x86' and src.name in ('translate-all.c', 'tci.c'):
            # Only the host measurement library pays for block-level tracing.
            from benchmark_system import instrument_source
            options = [*options, '-I' + str(src.parent)]
            group = 'system-profile'
            src = instrument_source(src, out/group)
        instrument = profile_demo and src.name in (
            'Mobile.cpp', 'Video.cpp', 'MetalDisplay.mm', 'host_metal.mm', 'x86_cpu_unicorn.cpp')
        if instrument:
            group = 'profile'
        if instrument or (device_tests and (src.parent == HERE/'runtime' or
                                            src.name in ('Video.cpp', 'host_metal.mm', 'x86_cpu_unicorn.cpp', 'registry.cpp'))):
            options = [*options, '-DNEO98_DEVICE_TESTING=1', '-I' + str(ROOT/'mobile/runtime')]
        # libtool discards directory names in the archive. Preserve each
        # group's identity so e.g. the two cpu.c files have distinct symbols
        # in Xcode's debug map.
        obj = f'{group}/{group}-{src.name}.o'
        assert obj not in objects, obj
        objects.append(obj)
        cc = 'clang++' if src.suffix in ('.cpp', '.mm') else 'clang'
        flags = shlex.join(common + options).replace('$', '$$')
        if tci_lab and ((group == 'uc' and src.name == 'cacheinfo.c') or
                        (group == 'x86' and src.name in (
                            'tci.c', 'tcg.c', 'tcg-op.c', 'translate.c', 'translator.c', 'exec.c', 'memory.c'))):
            lab_inputs[src.name] = (src, obj, flags)
        ninja.extend([f'build {obj}: compile {escape(src)}', f'  cc = /usr/bin/{cc}', f'  flags = {flags}'])

    compile_one(ROOT/'src/fiber_aarch64.S', 'runtime', [])
    for name in sources:
        # The desktop debugger's memory snapshot walker uses mach_vm on macOS.
        if name == 'x86_state_fields': continue
        compile_one(ROOT/'src'/f'{name}.cpp', 'runtime', cpp)
    if not core_only:
        from dependencies import prepare
        prepare(compile_one, cpp, out, sdk)
        if device_tests:
            # Reuse desktop pixel expectations on the physical GPU. Some
            # fixtures call Begin inside assert, even in the Release app.
            for test in ('metal_passes', 'd3d_color_mask_metal', 'd3d_alpha_test_metal',
                         'd3d_shader_msl', 'mipmap_metal', 'd3d_compressed_cube_metal'):
                compile_one(ROOT/'tools'/f'test_{test}.cpp', 'check',
                            [*cpp, '-UNDEBUG', '-Dmain=check_' + test])
    library = 'libNeo98Demo.a' if profile_demo else 'libNeo98Core.a'
    if profile_system:
        library = 'libNeo98System.a'
    ninja += [f'build {library}: archive ' + ' '.join(objects), f'default {library}']
    if tci_lab:
        from tci_variants import archives
        ninja += archives(out, lab_inputs, objects, profile=sdk == 'macosx', arm64=tci_arm64,
                          paths=tci_paths, tuned=tci_tuned)
    Path('build.ninja').write_text('\n'.join(ninja) + '\n')
    subprocess.run(['ninja', '-j', str(jobs), '-k', '8'], check=True)
    if tci_tuned and sdk != 'macosx':
        # All threaded targets are labels within one function. Bound the
        # entire object text so a changed code layout fails at build time,
        # before any signed 16-bit handler displacement can overflow.
        sections = xcrun(sdk, 'size', '-m', 'tci-lab/tuned.c.o', 'tci-lab/reuse.c.o')
        sizes = re.findall(r'Section \(__TEXT, __text\):\s*(\d+)', sections)
        if len(sizes) != 2 or any(not 0 < int(n) <= 32768 for n in sizes):
            raise RuntimeError('Cannot verify TUNED/REUSE handler offsets. Check the compiler layout '
                               'or build with NEO98_TCI_VARIANT=DEFAULT for legacy TCI.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sdk', choices=TRIPLE)
    parser.add_argument('-j', '--jobs', type=int, default=5)
    parser.add_argument('--core-only', action='store_true')
    parser.add_argument('--profile-demo', action='store_true', help='separate macOS demo measurement library')
    parser.add_argument('--profile-system', action='store_true', help='separate macOS system measurement library')
    lab = parser.add_mutually_exclusive_group()
    lab.add_argument('--tci-tuned', action='store_true', help='compare RAM and fused handlers on PATHS')
    lab.add_argument('--tci-paths', action='store_true', help='compare REP and indirect chaining on ASM_REGS')
    lab.add_argument('--tci-arm64', action='store_true', help='compare precompiled ARM64 dispatch and resident registers')
    lab.add_argument('--tci-lab', action='store_true', help='also build isolated non-JIT experiment libraries')
    args = parser.parse_args()
    build(args.sdk, args.jobs, args.core_only, args.profile_demo, args.profile_system,
          args.tci_lab, args.tci_arm64, args.tci_paths, args.tci_tuned)
