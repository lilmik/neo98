#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Replay the upstream action_times.py plan on a private Simplified Chinese desktop."""
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import threading
import time

from guest_drive import ROOT, clone, environment
from action_times import actions, cpu_ns, SETTLE_MS, QUIET_MS, CHUNK_MS


def localize(step):
    # The diagnostic input API takes guest bytes for window captions.
    # os.fsdecode preserves those bytes when subprocess constructs environ.
    if step.startswith(('wait=', 'close=')):
        for old, new in (('Untitled - Notepad', '无标题 - 记事本'), ('Document - WordPad', '文档 - 写字板'),
                         ('untitled - Paint', '未命名 - 画图'), ('Control Panel', '控制面板'),
                         ('|Open', '|打开'), ('|Run', '|运行'), ('|Display Properties', '|显示 属性')):
            step = step.replace(old, new)
        return os.fsdecode(step.encode('gbk'))
    return step


def make_plan(rounds, output, subset, shots, visibility=False):
    steps = ['0:wait=Shell_TrayWnd', f'0:idle={SETTLE_MS}']
    points = []
    count = 2

    def add(items):
        nonlocal count
        for step in items:
            steps.append('0:' + localize(step))
            if step.split('=')[0] in ('idle', 'wait', 'waitchild'):
                count += 1

    if visibility:
        # Explorer may restore My Computer on logon. Close it in this private
        # session and verify the desktop colour before starting any timers.
        add(['close=我的电脑', f'idle={SETTLE_MS}', 'wait=440,250,008080'])

    for i, (name, before, work, after) in enumerate(actions(rounds)):
        if subset and i not in subset:
            continue
        add(before)
        if name == 'Explorer: scroll 10 pages':
            # The localized web view can retain focus after Alt+V. Focus a
            # row in the list, then start the timer at the next quiet point.
            add(['click=42,144@CabinetWClass|System'])
        if visibility and name == 'Explorer: close':
            # On this 800x600 Chinese desktop the same point is white in
            # the file list and teal on the desktop. Check *both* transitions.
            add(['wait=440,250,ffffff'])
            work = [*work, 'wait=440,250,008080']
        add([f'idle={SETTLE_MS}'])
        start = count-1
        quiet = sum(CHUNK_MS for step in work if step == f'idle={CHUNK_MS}') / 1000
        add(work)
        first_visible = count - 1 if work and work[-1].startswith(('wait=', 'waitchild=')) else None
        add([f'idle={QUIET_MS}'])
        points.append((i, name, start, count-1, quiet, first_visible))
        if shots:
            add(['tops=1', f'shot={output}/{i:02d}.png'])
        add(after)
        add([f'idle={QUIET_MS}'])
    add(['menu=quit'])
    return ';'.join(steps), points


def session(args, number, reuse=None):
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume = base / 'win98'
        clone(args.root.resolve(), volume)
        script, checks = make_plan(args.rounds, args.output, args.only, args.shots and number == 0, args.visibility)
        env = dict(environment(volume, 'fex'), NEO98_HOST_INPUT=script, NEO98_GPU='software', NEO98_APP_MODE='1')
        if args.profile or reuse is not None:
            env.update(NEO98_FEX_STATS='1')
        if reuse is not None:
            env['NEO98_FEX_REUSE'] = reuse
        command = [args.binary.resolve(strict=True), '--drive-c', volume, '--offline', '--no-microphone',
                   '--no-seamless', '--desktop', '800x600', '--crash-report-dir', base / 'crashes',
                   '--exe', r'C:\WINDOWS\EXPLORER.EXE', '--quiet']
        points = []
        cache = []
        positions = {end: name for _, name, _, end, _, _ in checks}
        with subprocess.Popen(command, cwd=ROOT, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT) as proc:
            watchdog = threading.Timer(32 + 4 * len(checks), proc.kill)
            watchdog.start()
            try:
                for line in proc.stdout:
                    if any(t in line for t in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed')):
                        raise RuntimeError('Application failure')
                    if line.startswith(b'NEO98 HOST input ') and b' reached after ' in line:
                        n = len(points)
                        points.append((time.monotonic(), cpu_ns(proc.pid)))
                        if n in positions:
                            watchdog.cancel()
                            watchdog = threading.Timer(28, proc.kill)
                            watchdog.start()
                            print('Completed', positions[n], flush=True)
                    elif args.shots and line.startswith(b'NEO98 HOST top ') and b'visible=1' in line:
                        print(line.split(b'class=')[-1][:96].decode('gbk', 'replace').strip(), flush=True)
                    elif line.startswith(b'NEO98 REUSE requested='):
                        counts = {k.decode(): int(v) for k, v in re.findall(rb'(\w+)=(\d+)', line)}
                        cache.append(counts)
                        print('Translation reuse', counts, flush=True)
                    elif args.profile and line.startswith(b'FEXSTATS '):
                        print(line.decode('ascii', 'replace').split(' cpu=')[0][:143], flush=True)
                proc.wait()
            finally:
                watchdog.cancel()
                if proc.poll() is None:
                    proc.kill()
        expected = sum(script.count(f'0:{op}=') for op in ('wait', 'waitchild', 'idle'))
        if proc.returncode or len(points) != expected:
            pending = next((name for _, name, _, end, _, _ in checks if end >= len(points)), 'shutdown')
            raise RuntimeError(f'Incomplete benchmark at {pending}, {len(points)} waits, exit {proc.returncode}')
        if reuse in ('1', 'check'):
            assert sum(row['hits'] for row in cache) > 0
            assert all(row['mismatches'] == 0 and row['bytes'] <= 32 * 1024 * 1024 and
                       row['entries'] <= 32768 for row in cache)
            if reuse == 'check':
                assert all(row['hits'] == row['checked'] for row in cache)
        if reuse == '0':
            assert not cache
        result = []
        for i, name, a, b, quiet, visible in checks:
            wall = max(0.0, points[b][0] - points[a][0] - QUIET_MS / 1000 - quiet)
            cpu = (points[b][1] - points[a][1]) / 1e9
            row = dict(id=i, name=name, wall_ms=round(wall*1000, 2), cpu_ms=round(cpu*1000, 2))
            if visible is not None:
                row['visible_ms'] = round((points[visible][0] - points[a][0]) * 1000, 2)
            result.append(row)
        return result, cache


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--rounds', type=int, default=3)
    parser.add_argument('--sessions', type=int, default=2)
    parser.add_argument('--shots', action='store_true')
    parser.add_argument('--profile', action='store_true')
    parser.add_argument('--visibility', action='store_true',
                        help='Also check when Explorer uncovers the default teal desktop (800x600)')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--compare', action='store_true', help='Alternate sessions with and without translation reuse')
    group.add_argument('--check-reuse', action='store_true', help='Retranslate and compare each proposed cache hit')
    parser.add_argument('--only', type=int, nargs='+')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/actions')
    args = parser.parse_args()
    if min(args.sessions, args.rounds) < 1:
        parser.error('Positive session and round counts required')
    os.environ['NEO98_WIN98_ROOT'] = str(args.root.resolve())
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    rows, baseline, counters = [], [], []
    for i in range(args.sessions):
        modes = (('0', '1') if i % 2 == 0 else ('1', '0')) if args.compare else ('check' if args.check_reuse else None,)
        for mode in modes:
            values, cache = session(args, i, mode)
            (baseline if mode == '0' else rows).extend(values)
            counters.extend(cache)
    for name in dict.fromkeys(row['name'] for row in rows):
        values = [row['wall_ms'] for row in rows if row['name'] == name]
        visible = [row['visible_ms'] for row in rows if row['name'] == name and 'visible_ms' in row]
        ui = f', visible {statistics.median(visible):.2f} ms' if visible else ''
        print(name, statistics.median(values), 'ms', len(values), 'samples' + ui)
    (args.output / 'results.json').write_text(json.dumps(rows, indent=2) + '\n')
    if baseline:
        (args.output / 'uncached.json').write_text(json.dumps(baseline, indent=2) + '\n')
    if counters:
        (args.output / 'reuse.json').write_text(json.dumps(counters, indent=2) + '\n')
