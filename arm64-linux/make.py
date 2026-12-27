#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate the AArch64 Ninja graph. The optional state build uses the upstream ELF writer."""
import argparse
import json
from pathlib import Path
import shlex
import subprocess

import build_fex_host as fex
import build_vulkan_shaders
import native_app as native

parser = argparse.ArgumentParser()
parser.add_argument('--state', action='store_true')
args = parser.parse_args()
native.arm64_table()
shader_header = Path('build/generated/vulkan_shaders.h')
inputs = [Path('tools/build_vulkan_shaders.py'), *Path('tools/shaders').glob('linux_*')]
if not shader_header.exists() or any(i.stat().st_mtime_ns > shader_header.stat().st_mtime_ns for i in inputs):
    build_vulkan_shaders.generate(shader_header)
mode = 'state' if args.state else 'build'
cache = 'state-obj' if args.state else 'obj'
# Never relink the installed host under a running session. Publish
# neo98-host and its matching layout together after both checks.
out = Path('build/neo98-state' if args.state else 'build/neo98-fast')
flags = ('-std=c++17 -O2 -fno-omit-frame-pointer -DNEO98_RUNTIME_CONTENT '
         '-DNEO98_NO_REGISTRY_IMAGE -DNEO98_WITH_DOSBOX -DNEO98_WITH_VULKAN '
         '-D_REENTRANT -Ibuild/generated')
libs = ('z SDL2-2.0 vulkan gtk-3 gdk-3 gdk_pixbuf-2.0 freetype cairo gio-2.0 '
        'gobject-2.0 glib-2.0 X11 Xext').split()
sonames = ['1', '0', '1', '0', '0', '0', '6', '2', '0', '0', '0', '6', '6']
link = "clang++ -fuse-ld=lld $in build/unicorn-host/lib/libunicorn.so.2 " \
       "-Wl,-rpath,'$$ORIGIN/unicorn-host/lib' -pthread -ldl " + ' '.join(
           f'-l:lib{lib}.so.{v}' for lib, v in zip(libs, sonames))
if args.state:
    link += ' -Wl,--build-id=sha1'

sources = ['src/' + unit + '.cpp' for unit in native.sources] + [
    'src/fiber_aarch64.S', 'tools/host_state_alloc_linux.cpp', 'tools/host_devices/linux.cpp',
    'tools/host_dos_vm.cpp', 'tools/neo98_linux.cpp', 'tools/host_vulkan.cpp',
    'tools/vulkan_program.cpp', 'src/d3d_shader_msl.cpp']
manifest = []
objects = []
with Path('build', mode+'.ninja').open('w') as f:
    def rule(name, command, dependencies=True):
        print(f'rule {name}\n  command = {command}', file=f)
        if dependencies:
            print('  depfile = $out.d\n  description = CXX $in', file=f)
    rule('cc', 'clang++ ' + flags + ' ${extra}-MMD -MF $out.d -c $in -o $out')
    if args.state:
        # Keep the addresses and types of static storage visible to DWARF.
        # Same pass pipeline as tools/native_build.py --neo98-state-layout.
        pipeline = subprocess.check_output(['opt-19', '-passes=default<O2>', '-print-pipeline-passes',
                                            '-disable-output', '/dev/null'], text=True).strip()
        pipeline = shlex.quote(','.join(p for p in pipeline.split(',') if p != 'globalopt'))
        debug = ' -g -fstandalone-debug -mno-omit-leaf-frame-pointer -Xclang -disable-llvm-passes '
        rule('layout', 'clang++ ' + flags + debug +
             '-emit-llvm -MMD -MF $out.d -MT $out -c $in -o $out.raw.bc && ' +
             'opt-19 -passes=' + pipeline + ' $out.raw.bc -o $out.bc && ' +
             'clang++ -O2' + debug + '-fno-omit-frame-pointer -c $out.bc -o $out && ' +
             'rm -- $out.raw.bc $out.bc')
    rule('link', link + ' -o $out', False)
    for source in sources:
        obj = f'build/{cache}/{source}.o'
        kind = 'layout' if args.state and source.startswith('src/') and source.endswith('.cpp') else 'cc'
        print(f'build {obj}: {kind} {source}', file=f)
        if source == 'tools/neo98_linux.cpp':
            print('  extra = -DNEO98_WITH_CHS_FONTS ', file=f)
        objects.append(obj)
        manifest.append(dict(source=str(Path(source).resolve()), object=str(Path(obj).resolve())))
    objects += ['build/fex-adapter.o', *[str(fex.BUILD / lib) for lib in fex.LIBRARIES]]
    print('build', str(out) + ': link', ' '.join(objects), file=f)
    if not args.state:
        # Run the same runtime against a fake device provider and two SDL
        # virtual gamepads. Keep it out of the normal build and installation.
        fixture = 'build/check/test-host-devices.o'
        print('build', fixture + ': cc tools/test_host_devices_guest.cpp', file=f)
        print('  extra = -DNEO98_WITH_CHS_FONTS ', file=f)
        hardware = [obj for obj in objects if not obj.endswith(('/tools/neo98_linux.cpp.o',
                                                                 '/tools/host_devices/linux.cpp.o'))]
        print('build build/check/test-host-devices: link', *hardware, fixture, file=f)
        print('default', out, file=f)
if args.state:
    Path(str(out) + '.objects.json').write_text(json.dumps(manifest))
