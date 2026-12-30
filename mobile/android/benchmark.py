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


def check_build(path: Path, engine: str, *, graphics=False) -> None:
    with zipfile.ZipFile(path) as archive:
        lib = archive.read('lib/arm64-v8a/libneo98.so')
        required = (b'Neo98Trial', b'Neo98-Tablet-Trial', b'N98done_', b'"boot_trace"', b'boot-only')
        if graphics:
            required += (b'Neo98GfxTrial', b'"guest_frames"')
        if any(marker not in lib for marker in required):
            raise ValueError(f'Expected a dedicated tablet trial build: {path.name}')
        if (b'NEO98_FEX_CRC_MIXED' in lib) != (engine == 'fex'):
            raise ValueError(f'Wrong provider in {path.name}')


class Tablet:
    def __init__(self, serial: str, pages: int):
        if not re.fullmatch(r'emulator-[0-9]+', serial):
            raise ValueError('Use the project tablet AVD only')
        self.adb = ['adb', '-s', serial]
        avds = {4096: 'Neo98Tablet', 16384: 'Neo98Tablet16K'}
        if self.run('emu', 'avd', 'name').splitlines()[0] != avds[pages]:
            raise ValueError('Unexpected AVD name')
        if self.run('shell', 'getprop', 'ro.product.cpu.abi') != 'arm64-v8a':
            raise ValueError('Required ABI: arm64-v8a')
        if self.run('shell', 'wm', 'size') != 'Physical size: 2560x1600':
            raise ValueError('Use the default 2560x1600 Pixel Tablet geometry')
        if self.run('shell', 'wm', 'user-rotation') != 'lock 0':
            raise ValueError('Lock the AVD in landscape (wm user-rotation lock 0)')
        self.pages = int(self.run('shell', 'getconf', 'PAGE_SIZE'))
        if self.pages != pages:
            raise ValueError(f'Expected host pages of {pages} bytes, found {self.pages}')

    def run(self, *args, script=None, timeout=90) -> str:
        return subprocess.run([*self.adb, *args], input=script, check=True, text=True,
                              stdout=subprocess.PIPE, timeout=timeout).stdout.strip()

    def private(self, script: str):
        self.run('shell', '-T', 'run-as', PACKAGE, 'sh', '-s',
                 script=SCRATCH + script, timeout=240)

    def stop(self):
        self.run('shell', 'am', 'force-stop', PACKAGE)

    def trial(self, path: Path, screenshot: Path, boot_only=False, *, graphics='', fixture=None,
              install=True) -> dict:
        self.stop()
        if install:
            self.run('install', '-r', str(path))
        try:
            if boot_only:
                prepare = 'printf "%s\\nboot-only\\n" "$sid" > "$dst/.ready"\n'
            else:
                page = shlex.quote(offline_page())
                prepare = (f'printf "%s" {page} > "$dst/C/N98CPU.HTM"\n'
                           'echo "$sid" > "$dst/.ready"\n')
            if graphics:
                prepare += f'printf "%s" {shlex.quote(graphics)} > "$dst/.graphics"\n'
            self.private(CLEAN + COPY + prepare)
            if fixture:
                # Only populate the just-created private scratch drive.
                import base64
                payload = base64.b64encode(fixture.read_bytes()).decode('ascii')
                self.private('test ! -e "$dst/C/N98GFX.EXE"\n'
                             f'echo {payload} | base64 -d > "$dst/C/N98GFX.EXE"\n')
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
            gpu = bool(graphics) and not graphics.startswith('browser ')
            tag = 'Neo98GfxTrial' if gpu else 'Neo98Trial'
            deadline = time.monotonic() + (105 + int(graphics.split()[3]) if gpu else 200)
            while time.monotonic() < deadline:
                time.sleep(2)
                log = self.run('logcat', '--pid=' + pid, '-d', '-v', 'raw', '-s', tag + ':I', 'Neo98GPU:I')
                records = [json.loads(line) for line in log.splitlines() if line.startswith('{"status"')]
                if records:
                    if len(records) != 1:
                        raise RuntimeError('Ambiguous trial log')
                    row = records[0]
                    if graphics:
                        row['renderer'] = next((line for line in log.splitlines()
                                                if line.startswith('Renderer ')), '')
                        row['presentation_fallback'] = any(
                            'Using synchronized CPU presentation' in line for line in log.splitlines())
                    return row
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


def verify_boot_trace(row):
    trace = row['boot_trace']
    pre, post = trace['pre_shell'], trace['post_shell']
    # Durations are truncated to microseconds; the original trial uses ms.
    shell = trace['setup_us'] + trace['start_us'] + pre['wall_us']
    boot = shell + post['wall_us']
    if any(abs(measured - 1000 * row[key]) > 1000
           for measured, key in ((shell, 'shell_ms'), (boot, 'boot_ms'))):
        raise RuntimeError('Boot phases disagree with original time boundaries')
    for phase in (pre, post):
        work = sum(phase[k] for k in ('step_us', 'display_us', 'notify_us', 'idle_us'))
        surface = sum(phase[k] for k in ('lock_us', 'fill_us', 'post_us'))
        if (min(phase.values()) < 0 or work > phase['wall_us']
                or surface > phase['display_us']
                or phase['frames'] + phase['retries'] > phase['displays']):
            raise RuntimeError('Invalid or overlapping boot measurements')
    compiled = pre['compiles'] + post['compiles']
    if (compiled > 0) != (row['engine'] == 'fex'):
        raise RuntimeError('Translation count does not match selected backend')


def summarize(pairs):
    def report(label, *fields):
        reuse = [sum(p['reuse'][field] for field in fields) for p in pairs]
        fex = [sum(p['fex'][field] for field in fields) for p in pairs]
        if min(reuse) > 0:
            gain = statistics.median(100 * (1 - b / a) for a, b in zip(reuse, fex))
            wins = sum(b < a for a, b in zip(reuse, fex))
            print(f'{label}: {statistics.median(reuse):.1f} -> {statistics.median(fex):.1f} ms, '
                  f'paired time saved {gain:+.2f}%, FEX faster in {wins}/{len(pairs)}')

    for field in ('boot_ms', 'home_ms', 'page_ms', 'boot_cpu_ms', 'home_cpu_ms', 'page_cpu_ms',
                  'js_ms', 'layout_ms', 'scroll_ms'):
        report(field, field)
    if all(pair['reuse']['status'] == 'ok' for pair in pairs):
        # Sum within a trial first. Gaps for stabilization and typing the
        # address are deliberately not measured as application work.
        report('timed_total_ms', 'boot_ms', 'home_ms', 'page_ms')
        report('timed_total_cpu_ms', 'boot_cpu_ms', 'home_cpu_ms', 'page_cpu_ms')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--page-size', type=int, choices=(4096, 16384), default=4096)
    parser.add_argument('--boot-only', action='store_true', help='Stop at the first complete desktop frame')
    parser.add_argument('--output', type=Path, required=True, help='New directory for private results')
    parser.add_argument('--rounds', type=int, default=4, choices=range(1, 13))
    parser.add_argument('--first', choices=('reuse', 'fex'), default='reuse')
    parser.add_argument('--artifacts', type=Path, default=ROOT / 'build/android')
    args = parser.parse_args()
    if not args.boot_only:
        offline_page()
    apks = {v: args.artifacts / f'qa-{v}.apk' for v in ('reuse', 'fex')}
    for engine, path in apks.items():
        check_build(path, engine)
    tablet = Tablet(args.serial, args.page_size)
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
                row = tablet.trial(apks[engine], args.output / f'{index + 1}-{engine}.png', args.boot_only)
                data = json.dumps(dict(pair=index + 1, variant=engine, page_size=tablet.pages, **row))
                print(data, flush=True)
                print(data, file=stream, flush=True)
                backend = 'unicorn' if engine == 'reuse' else 'fex'
                expected = 'boot-only' if args.boot_only else 'ok'
                if (row['status'] != expected or row['engine'] != backend
                        or row['desktop'] != [1280, 800] or not 0 < row['shell_ms'] <= row['boot_ms']):
                    raise RuntimeError('Invalid trial; inspect the local screenshot and record')
                if not args.boot_only and (row['checksum'] != 58887 or row['scroll_y'] != 768
                        or row['home'] != row['desktop'] or not 0 < row['title_ms'] <= row['home_ms']
                        or row['page_ms'] <= 0):
                    raise RuntimeError('Incorrect RetroZilla trial result')
                verify_boot_trace(row)
                pair[engine] = row
            pairs.append(pair)
    summarize(pairs)


if __name__ == '__main__':
    main()
