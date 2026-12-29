#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare PATHS and tuned mobile cores on disposable Win98 desktops on macOS."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
from statistics import mean, median
import subprocess
import sys
import tempfile

from benchmark_tci import HERE, LAB, ROOT, TUNED_VARIANTS, build, copy_drive, validate_drive


def session(source, binary):
    with tempfile.TemporaryDirectory(dir=LAB) as tmp:
        drive = copy_drive(source, tmp)
        subprocess.run([binary, '--disposable-copy', drive], cwd=tmp, check=True, timeout=300,
                       env=dict(os.environ, NEO98_CPU='unicorn'))
        return json.loads((Path(tmp) / 'profile.json').read_text())


def metrics(rows):
    cycle = ['portrait', 'landscape', 'close']
    stages = ['mount', 'desktop', 'logon', 'notepad', *cycle, 'reopen', *cycle,
              'calculator', 'paint', 'wordpad', 'stop']
    if [(r['boot'], r['stage']) for r in rows] != [(b, s) for b in (1, 2) for s in stages]:
        raise ValueError('Incomplete or unexpected desktop stages')
    # foreground_ms ends at the first frame of a stable foreground window,
    # before the harness waits for it to settle. Keep process CPU separate.
    result = dict(cpu=sum(r['cpu_ms'] for r in rows),
                  wall=sum(r['wall_ms'] for r in rows),
                  ready_sum=sum(r.get('foreground_ms', r['wall_ms']) for r in rows))
    for boot in (1, 2):
        mount, ready = [r['wall_ms'] for r in rows if r['boot'] == boot][:2]
        result[f'desktop_{boot}'] = mount + ready
        result[f'after_mount_{boot}'] = ready
    for stage in ('notepad', 'reopen', 'calculator', 'paint', 'wordpad', 'portrait', 'landscape'):
        result[stage] = mean(r['foreground_ms'] for r in rows if r['stage'] == stage)
    if any(not math.isfinite(n) or n <= 0 for n in result.values()):
        raise ValueError('Invalid desktop timings')
    return result


def summarize(rounds, variants):
    # Compare within rounds, including when a candidate ran first.
    result = {}
    for key in rounds[0][variants[0]]:
        values = {v: [r[v][key] for r in rounds] for v in variants}
        pairs = {}
        for v in variants[1:]:
            savings = [100 * (1 - new / old) for old, new in zip(values[variants[0]], values[v])]
            pairs[v] = dict(median=median(savings), low=min(savings), high=max(savings), samples=savings)
        result[key] = dict(median_ms={v: median(times) for v, times in values.items()},
                           time_saved_pct=pairs)
    return result


def main(args):
    source = validate_drive(args.drive)
    for filename in ('WINDOWS/NOTEPAD.EXE', 'WINDOWS/CALC.EXE',
                     'Program Files/Accessories/MSPAINT.EXE', 'Program Files/Accessories/WORDPAD.EXE'):
        if not (source / filename).is_file():
            raise ValueError(f'Missing required program {filename}')
    if args.rounds < 1:
        raise ValueError('Choose at least one round')
    variants = TUNED_VARIANTS if args.all else (TUNED_VARIANTS[0], TUNED_VARIANTS[-1])
    if args.rounds % len(variants):
        print(f'Order is unbalanced. Use a multiple of {len(variants)} rounds for comparisons.')
    os.umask(0o077)
    LAB.mkdir(parents=True, exist_ok=True)
    if args.out:
        out = args.out.resolve()
        if source == out or source in out.parents:
            raise ValueError('Choose an output directory outside the source drive')
        out.mkdir(parents=True)
    else:
        out = Path(tempfile.mkdtemp(prefix='desktop-', dir=LAB))
    print(out, flush=True)
    subprocess.run([sys.executable, HERE / 'build_core.py', 'macosx', '--tci-tuned'], cwd=ROOT, check=True)
    build(system=True, variants=variants)
    binaries = {v: LAB / f'system-{v}' for v in variants}
    hashes = {v: hashlib.sha256(path.read_bytes()).hexdigest() for v, path in binaries.items()}
    rounds = []
    # Balanced Latin square for the full comparison, AB/BA for the pair.
    offsets = (0, 1, 3, 2) if args.all else (0, 1)
    for i in range(args.rounds):
        timings = {}
        for offset in offsets:
            v = variants[(i + offset) % len(variants)]
            rows = session(source, binaries[v])
            (out / f'round-{i + 1}-{v}.json').write_text(json.dumps(rows, indent=2) + '\n')
            times = timings[v] = metrics(rows)
            print(f"{i+1}/{args.rounds} {v} desktop {times['desktop_1']:.1f}/{times['desktop_2']:.1f} ms, "
                  f"CPU {times['cpu']:.1f} ms", flush=True)
        rounds.append(timings)
        summary = summarize(rounds, variants)
        report = dict(runtime='macOS mobile core', reference=variants[0], sha256=hashes,
                      orders=[list(r) for r in rounds], rounds_ms=rounds, summary=summary)
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'Time saved vs {variants[0]} (paired median and range)')
    for key, item in summary.items():
        print(f'{key:16}' + ''.join(f" {v} {s['median']:+.2f}% [{s['low']:+.2f}, {s['high']:+.2f}]"
                                   for v, s in item['time_saved_pct'].items()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--drive', type=Path, required=True, help='installed Win98 C directory')
    parser.add_argument('--rounds', type=int, default=4, help='paired rounds, default 4')
    parser.add_argument('--all', action='store_true', help='also measure the two individual optimizations')
    parser.add_argument('--out', type=Path, help='new directory for raw records and summary.json')
    try:
        main(parser.parse_args())
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
