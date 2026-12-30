#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the native CPU fixtures in an isolated directory on a Neo98 tablet AVD."""
import argparse
import re
import subprocess

from build_cpu_checks import FIXTURES, OUT, binary_name


def cases_for(check, page):
    """Yield (environment prefix, arguments, required backend or page marker)."""
    if check == 'host-pages':
        yield (), (), f'PASS FEX native page size={page}'
    elif check == 'fallback':
        for reason in ('crc', 'exec'):
            marker = f'PASS CPU fallback denial={reason} engine=unicorn page={page}'
            yield ('env', f'NEO98_TEST_FEX_DENY={reason}'), (), marker
    else:
        engine = f'CPU CHECK engine=fex page={page}'
        if check == 'image-data':
            if page == 4096:
                yield (), ('0', '0'), engine  # Expected skip from a verified FEX CPU.
            else:
                for mode in (*range(7), *range(10, 18)):
                    for dual in ('0', '1'):
                        yield (), (str(mode), dual), engine
        else:
            yield (), (), engine


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--test', action='append', choices=FIXTURES,
                        help='Run only the named fixture (repeatable)')
    args = parser.parse_args()
    if not re.fullmatch(r'emulator-[0-9]+', args.serial):
        parser.error('Use a project tablet emulator')
    adb = ['adb', '-s', args.serial]

    def run(*command):
        return subprocess.check_output([*adb, *command], text=True, timeout=60).strip()

    avd = run('emu', 'avd', 'name').splitlines()[0]
    page = int(run('shell', 'getconf', 'PAGE_SIZE'))
    if (avd, page) not in (('Neo98Tablet', 4096), ('Neo98Tablet16K', 16384)):
        parser.error('Unexpected AVD or native page size')
    selected = list(dict.fromkeys(args.test or FIXTURES))
    files = [binary_name(check) for check in selected]
    if not all((OUT / name).is_file() for name in files):
        parser.error('Build all fixtures with build_cpu_checks.py first')
    root = run('shell', 'mktemp', '-d', '/data/local/tmp/neo98-cpu.XXXXXXXX')
    if not re.fullmatch(r'/data/local/tmp/neo98-cpu\.[a-zA-Z0-9]+', root):
        raise RuntimeError('Unexpected temporary directory')
    paths = [root + '/' + name for name in files]
    count, skipped, failed = 0, 0, []
    try:
        run('push', *(str(OUT / name) for name in files), root + '/')
        run('shell', 'chmod', '700', *paths)
        for check, path in zip(selected, paths):
            for env, case, marker in cases_for(check, page):
                result = subprocess.run([*adb, 'shell', *env, path, *case],
                                        capture_output=True, text=True, timeout=60)
                out = result.stdout + result.stderr
                label = ' '.join((check, *env, *case))
                print(label, out.rstrip(), flush=True)
                if (check == 'image-data' and page == 4096 and result.returncode == 77
                        and marker in out and 'CPU IMAGE DATA SKIP' in out):
                    skipped += 1
                    continue
                if result.returncode or marker not in out or 'PASS' not in out:
                    failed.append(label)
                    if check == 'host-pages' or marker not in out:
                        raise RuntimeError(f'Host or backend mismatch in {label}')
                else:
                    count += 1
    finally:
        run('shell', 'rm', '-f', *paths)
        run('shell', 'rmdir', root)
    print(f'Native page {page}: {count} passed, {skipped} skipped, {len(failed)} failed')
    if failed:
        raise SystemExit('Failed: ' + ', '.join(failed))


if __name__ == '__main__':
    main()
