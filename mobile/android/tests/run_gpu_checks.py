#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify the Android renderer, presentation and resource lifecycle on a project tablet."""
import argparse
import re
import subprocess

from build_gpu_checks import OUT


CHECKS = {
    'test-vulkan': ('VULKAN PASS:', 'VULKAN PACKED CLIP PASS:', 'VULKAN SIGNED BYTES SHADER PASS:',
                    'VULKAN CLIPPED SKY PASS:'),
    'test-android-present': ('ANDROID VULKAN WSI PIXELS PASS', 'ANDROID PRESENT END SESSION 2 PASS'),
    'test-android-upload': ('ANDROID UPLOAD native PASS:', 'ANDROID UPLOAD forced decode PASS:'),
    'test-android-session': ('SESSION PASS boot=1', 'SESSION PASS boot=2', 'ANDROID D24 TRANSFER PASS'),
    'test-android-batch': ('ANDROID BATCH disabled PASS', 'ANDROID BATCH enabled PASS',
                           'ANDROID BATCH PIXELS PASS: identical readback',
                           'ANDROID BINDINGS merged PASS', 'ANDROID BINDINGS unmerged PASS',
                           'ANDROID BINDINGS PIXELS PASS: identical readback'),
    'test-android-vertex': ('ANDROID VERTEX converted PASS',
                            'ANDROID VERTEX PIXELS PASS', 'ANDROID CLIP PIXELS PASS', 'VULKAN clip=fragment'),
    'test-android-target': ('ANDROID TARGET disabled PASS', 'ANDROID TARGET enabled PASS',
                            'ANDROID TARGET PIXELS PASS: identical readback'),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--require-bc', action='store_true',
                        help='Require native BC1, BC2 and BC3 sampling on this driver')
    parser.add_argument('--test', action='append', choices=CHECKS)
    parser.add_argument('--fragment-clip', action='store_true',
                        help='Force the optional shaderClipDistance feature off in the Vulkan integration suite')
    parser.add_argument('--d24', action='store_true',
                        help='Require D24S8 attachments and depth copies on a driver supporting them')
    parser.add_argument('--clip-lists', action='store_true',
                        help='Exercise the llvmpipe workaround in Vulkan, vertex or batch checks')
    args = parser.parse_args()
    if args.clip_lists and (not args.test or set(args.test) - {'test-vulkan', 'test-android-vertex', 'test-android-batch'}):
        parser.error('Use --clip-lists with the Vulkan, vertex or batch checks')
    if not re.fullmatch('emulator-[0-9]+', args.serial):
        parser.error('Use a project tablet emulator')
    adb = ['adb', '-s', args.serial]

    def run(*command):
        return subprocess.check_output([*adb, *command], timeout=90, text=True).strip()

    avd = run('emu', 'avd', 'name').splitlines()[0]
    page = int(run('shell', 'getconf', 'PAGE_SIZE'))
    if (avd, page) not in (('Neo98Tablet', 4096), ('Neo98Tablet16K', 16384)):
        parser.error('Unexpected AVD or native page size')
    selected = list(dict.fromkeys(args.test or CHECKS))
    if not all((OUT / name).is_file() for name in selected):
        parser.error('Run build_gpu_checks.py first')
    root = run('shell', 'mktemp', '-d', '/data/local/tmp/neo98-gpu.XXXXXXXX')
    if not re.fullmatch(r'/data/local/tmp/neo98-gpu\.[A-Za-z0-9]{8}', root):
        raise RuntimeError('Unexpected temporary directory')
    paths = [root + '/' + name for name in selected]
    try:
        run('push', *[str(OUT / name) for name in selected], root + '/')
        run('shell', 'chmod', '700', *paths)
        for name, path in zip(selected, paths):
            flags = ['--require-bc'] if args.require_bc and name == 'test-android-upload' else []
            environment = ['NEO98_GPU_STATS=1']
            if args.fragment_clip:
                environment.append('NEO98_VULKAN_FRAGMENT_CLIP=1')
            if args.d24:
                environment.append('NEO98_VULKAN_D24=1')
            if args.clip_lists:
                environment.append('NEO98_VULKAN_CPU_CLIP_LISTS=1')
            result = subprocess.run([*adb, 'shell', 'env', *environment, path, *flags],
                                    capture_output=True, text=True, timeout=120)
            output = result.stdout + result.stderr
            print(name, output.rstrip(), flush=True)
            markers = CHECKS[name]
            cpu_lists = 'cpu_clip_lists=1' in output
            if name == 'test-android-vertex':
                expected = 'CPU lists' if cpu_lists else 'direct'
                markers += (f'ANDROID VERTEX {expected} PASS',)
            if (result.returncode or any(marker not in output for marker in markers)
                    or (cpu_lists and 'VULKAN clip=hardware' in output)
                    or (args.fragment_clip and 'VULKAN clip=fragment' not in output)
                    or (args.clip_lists and not cpu_lists)
                    or (args.d24 and 'depth=D24S8' not in output)):
                raise RuntimeError(f'GPU test {name} failed (exit {result.returncode})')
    finally:
        run('shell', 'rm', '-f', *paths)
        run('shell', 'rmdir', root)
    print(f'Native page {page}: {len(selected)} GPU checks passed')


if __name__ == '__main__':
    main()
