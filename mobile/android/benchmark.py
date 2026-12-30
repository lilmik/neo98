#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Paired, disposable Win98 trials on the project's ARM64 Android tablet AVD."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import shlex
import statistics
import subprocess
import textwrap
import time
import zipfile

ROOT = Path(__file__).resolve().parents[2]
PACKAGE = 'org.neo98.mobile'
SCRATCH = '''set -eu
set -- files/Systems/????????-????-????-????-????????????
test "$#" -eq 1
test -d "$1/C"
test -f "$1/C.registry"
sid=${1##*/}
case "$sid" in *[!a-fA-F0-9-]*) exit 2;; esac
test ! -L cache
test ! -L cache/Neo98-Tablet-Trial
dst="cache/Neo98-Tablet-Trial/$sid"
test ! -L "$dst"
'''
CLEAN = '''if test -d "$dst"; then
  test -f "$dst/.owner"
  test "$(cat "$dst/.owner")" = "$sid"
  rm -rf "$dst"
fi
'''
COPY = '''test ! -e "$dst"
test ! -L "$1/C"
test ! -L "$1/C.registry"
test -z "$(find "$1/C" -type l -print -quit)"
test -z "$(find "$1/C" -maxdepth 1 -iname 'N98CPU.HTM' -print -quit)"
mkdir -p "$dst"
echo "$sid" > "$dst/.owner"
cp -a "$1/C" "$dst/C"
cp -p "$1/C.registry" "$dst/C.registry"
'''


def offline_page() -> str:
    # One source of truth for both platforms. No Android-specific JS numbers.
    swift = (ROOT / 'ios/Neo98/SimulatorTrial.swift').read_text()
    page = swift.split('static let page = """\n', 1)[1].split('\n    """', 1)[0]
    if "document.title='N98done_'" not in page or "58887" not in page or "7400" not in page:
        raise ValueError('Review the iPad benchmark contract before running this test')
    return textwrap.dedent(page)


def check_build(path: Path, engine: str) -> None:
    with zipfile.ZipFile(path) as archive:
        lib = archive.read('lib/arm64-v8a/libneo98.so')
        if b'Neo98Trial' not in lib or b'Neo98-Tablet-Trial' not in lib or b'N98done_' not in lib:
            raise ValueError(f'Expected a dedicated tablet trial build: {path.name}')
        if (b'NEO98_FEX_CRC_MIXED' in lib) != (engine == 'fex'):
            raise ValueError(f'Wrong provider in {path.name}')


class Tablet:
    def __init__(self, serial: str):
        if not re.fullmatch(r'emulator-[0-9]+', serial):
            raise ValueError('Use the project tablet AVD only')
        self.adb = ['adb', '-s', serial]
        if self.run('emu', 'avd', 'name').splitlines()[0] != 'Neo98Tablet':
            raise ValueError('Unexpected AVD name')
        if self.run('shell', 'getprop', 'ro.product.cpu.abi') != 'arm64-v8a':
            raise ValueError('Required ABI: arm64-v8a')
        if self.run('shell', 'wm', 'size') != 'Physical size: 2560x1600':
            raise ValueError('Use the default 2560x1600 Pixel Tablet geometry')
        if self.run('shell', 'wm', 'user-rotation') != 'lock 0':
            raise ValueError('Lock the AVD in landscape (wm user-rotation lock 0)')
        self.pages = int(self.run('shell', 'getconf', 'PAGE_SIZE'))

    def run(self, *args, script=None, timeout=90) -> str:
        return subprocess.run([*self.adb, *args], input=script, check=True, text=True,
                              stdout=subprocess.PIPE, timeout=timeout).stdout.strip()

    def private(self, script: str):
        self.run('shell', '-T', 'run-as', PACKAGE, 'sh', '-s',
                 script=SCRATCH + script, timeout=240)

    def stop(self):
        self.run('shell', 'am', 'force-stop', PACKAGE)

    def trial(self, path: Path, screenshot: Path) -> dict:
        self.stop()
        self.run('install', '-r', str(path))
        try:
            page = shlex.quote(offline_page())
            self.private(CLEAN + COPY + f'printf "%s" {page} > "$dst/C/N98CPU.HTM"\n'
                         'echo "$sid" > "$dst/.ready"\n')
            self.run('shell', 'am', 'start', '-W', '-n', PACKAGE + '/.MainActivity')
            time.sleep(3)
            windows = self.run('shell', 'dumpsys', 'window')
            if not any('mCurrentFocus=' in line and PACKAGE + '/' in line
                       for line in windows.splitlines()):
                raise RuntimeError('Neo98 does not have focus')
            pid = self.run('shell', 'pidof', PACKAGE)
            if not pid.isdigit():
                raise RuntimeError('Expected a single Neo98 process')
            self.run('shell', 'input', 'tap', '740', '1104')  # Start the only system.
            deadline = time.monotonic() + 200
            while time.monotonic() < deadline:
                time.sleep(2)
                log = self.run('logcat', '--pid=' + pid, '-d', '-v', 'raw', '-s', 'Neo98Trial:I')
                records = [json.loads(line) for line in log.splitlines() if line.startswith('{"status"')]
                if records:
                    if len(records) != 1:
                        raise RuntimeError('Ambiguous trial log')
                    return records[0]
                if self.run('shell', 'pidof', PACKAGE) != pid:
                    raise RuntimeError('Neo98 exited during the trial')
            raise TimeoutError('No complete tablet trial')
        finally:
            try:
                picture = subprocess.check_output([*self.adb, 'exec-out', 'screencap', '-p'], timeout=15)
                screenshot.write_bytes(picture)
            finally:
                self.stop()
                self.private(CLEAN)


def summarize(pairs):
    for field in ('boot_ms', 'home_ms', 'page_ms', 'boot_cpu_ms', 'home_cpu_ms', 'page_cpu_ms',
                  'js_ms', 'layout_ms', 'scroll_ms'):
        reuse = [p['reuse'][field] for p in pairs]
        fex = [p['fex'][field] for p in pairs]
        if min(reuse) > 0:
            gain = statistics.median(100 * (1 - b / a) for a, b in zip(reuse, fex))
            print(f'{field}: {statistics.median(reuse):.1f} -> {statistics.median(fex):.1f} ms, '
                  f'paired time saved {gain:+.2f}%')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--output', type=Path, required=True, help='New directory for private results')
    parser.add_argument('--rounds', type=int, default=4, choices=range(1, 13))
    parser.add_argument('--first', choices=('reuse', 'fex'), default='reuse')
    parser.add_argument('--artifacts', type=Path, default=ROOT / 'build/android')
    args = parser.parse_args()
    offline_page()
    apks = {v: args.artifacts / f'qa-{v}.apk' for v in ('reuse', 'fex')}
    for engine, path in apks.items():
        check_build(path, engine)
    tablet = Tablet(args.serial)
    if tablet.pages != 4096:
        raise RuntimeError('Paired comparison requires a 4 KiB FEX host')
    args.output.mkdir(parents=True, exist_ok=False)
    pairs = []
    with (args.output / 'results.jsonl').open('x') as stream:
        for index in range(args.rounds):
            pair = {}
            order = list(apks)
            if (args.first == 'fex') != bool(index % 2):
                order.reverse()
            for engine in order:
                print(f'Pair {index + 1} / {engine}', flush=True)
                row = tablet.trial(apks[engine], args.output / f'{index + 1}-{engine}.png')
                data = json.dumps(dict(pair=index + 1, variant=engine, **row))
                print(data, flush=True)
                print(data, file=stream, flush=True)
                backend = 'unicorn' if engine == 'reuse' else 'fex'
                if (row['status'] != 'ok' or row['engine'] != backend or row['checksum'] != 58887
                        or row['scroll_y'] != 768 or row['desktop'] != [1280, 800]
                        or row['home'] != row['desktop'] or min(row[k] for k in
                            ('shell_ms', 'boot_ms', 'title_ms', 'home_ms', 'page_ms')) <= 0):
                    raise RuntimeError('Invalid trial; inspect the local screenshot and record')
                pair[engine] = row
            pairs.append(pair)
    summarize(pairs)


if __name__ == '__main__':
    main()
