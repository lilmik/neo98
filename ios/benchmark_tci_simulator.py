#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare RetroZilla on a booted iPad simulator against PATHS or an earlier TUNED build."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import plistlib
import shutil
from statistics import median
import subprocess
import time
import uuid

BUNDLE = 'org.neo98.Neo98Mobile'
BUILD = Path(__file__).resolve().parents[1] / 'build' / 'ios'
VARIANTS = ('paths', 'tuned')
TIMINGS = ('boot_ms', 'home_ms', 'home_cpu_ms', 'title_ms', 'local_ms',
           'js_ms', 'layout_ms', 'scroll_ms', 'work_cpu_ms')
FLAGS = ('--test-start', '--test-copy', '--test-inspect', '--test-50', '--test-browser-bench')


def sim(*args, env=None):
    return subprocess.check_output(['xcrun', 'simctl', *args], text=True, env=env, timeout=45).strip()


def identify(app, variant):
    info = plistlib.loads((app / 'Info.plist').read_bytes())
    if info.get('CFBundleIdentifier') != BUNDLE or info.get('DTPlatformName') != 'iphonesimulator':
        raise ValueError(f'Expected a Neo98 simulator app at {app}')
    binary = app / 'Neo98.debug.dylib'
    if not binary.exists():
        binary = app / 'Neo98'
    data = binary.read_bytes()
    symbols = subprocess.check_output(['nm', '-U', binary], text=True)
    names = {line.split()[-1] for line in symbols.splitlines() if line.strip()}
    if (not {'_helper_neo98_rep', '_neo98_prepare_block'} <= names
            or ('_neo98_update_section' in names) != (variant in ('tuned', 'prior'))
            or b'SimulatorTrial' not in data):
        raise ValueError(f'Build {variant} for the simulator with NEO98_DEVICE_TESTS=YES')
    return hashlib.sha256(data).hexdigest()


def temporary_folder(udid):
    root = Path(sim('get_app_container', udid, BUNDLE, 'data'))
    systems = list((root / 'Library/Application Support/Systems').glob('*/Machine.json'))
    if len(systems) != 1:
        raise ValueError('Expected one installed Win98 system')
    drive = systems[0].parent / 'C'
    if not (drive / 'Program Files/RetroZilla/retrozilla.exe').is_file():
        raise ValueError('Expected RetroZilla in the installed Win98 Program Files directory')
    if (drive / 'N98CPU.HTM').exists():
        raise ValueError('The test page name N98CPU.HTM is already in use')
    return root / 'tmp'


def write(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False, allow_nan=False) + '\n')


def collect(udid, tmp, run, dest):
    # about:home can start background update requests even when the
    # measured document uses file://. Disconnect only the guest adapter.
    env = dict(os.environ, SIMCTL_CHILD_NEO98_TEST_RUN=run, SIMCTL_CHILD_NEO98_NET_OFFLINE='1')
    sim('launch', '--terminate-running-process', udid, BUNDLE, *FLAGS, env=env)
    report = tmp / f'{run}-browser.json'
    end = time.monotonic() + 150
    while not report.is_file():
        if time.monotonic() > end:
            raise TimeoutError('Timed out waiting for RetroZilla after 150 seconds')
        time.sleep(0.2)
    shutil.copyfile(report, dest)
    image = report.with_suffix('.png')
    if image.is_file():
        shutil.copyfile(image, dest.with_suffix('.png'))
    home = tmp / f'{run}-home.png'
    if home.is_file():
        shutil.copyfile(home, dest.with_name(dest.stem + '-home.png'))


def metrics(data, run):
    if not isinstance(run, str) or data.get('run') != run or str(uuid.UUID(run)) != run.lower():
        raise ValueError('Mismatched report')
    if data.get('status') != 'ok':
        raise ValueError(data.get('status', 'Unknown status'))
    if data.get('checksum') != 58887 or data.get('scroll_y') != 768:
        raise ValueError('Incorrect JavaScript checksum or scroll position')
    size = data.get('desktop')
    if (not isinstance(size, list) or len(size) != 2 or any(type(x) != int or x <= 0 for x in size)
            or not isinstance(data.get('prompt'), bool)):
        raise ValueError('Invalid desktop size or prompt state')
    values = {}
    for key in TIMINGS:
        v = data.get(key)
        if type(v) not in (int, float) or not math.isfinite(v) or v <= 0:
            raise ValueError(f'Invalid {key}')
        values[key] = v
    return dict(desktop=size, prompt=data['prompt']), values


def summarize(pairs, reference='paths'):
    # Compute the ratio within each round before combining AB and BA runs.
    summary = {}
    for key in TIMINGS:
        baseline, tuned = ([pair[v][key] for pair in pairs] for v in (reference, 'tuned'))
        savings = [100 * (1 - b / a) for a, b in zip(baseline, tuned)]
        summary[key] = {reference + '_ms': median(baseline), 'tuned_ms': median(tuned),
                        'time_saved_pct': median(savings), 'samples_pct': savings}
    return summary


def analyze(out):
    plan = json.loads((out / 'plan.json').read_text())
    if plan.get('offline') is not True:
        raise ValueError('Only offline trials can be compared')
    reference = 'prior' if 'prior' in plan['sha256'] else 'paths'
    if set(plan['sha256']) != {reference, 'tuned'} or len(set(plan['sha256'].values())) != 2:
        raise ValueError('Expected two different builds')
    runs = {r['name']: r['run'] for r in plan['trials']}
    if plan['rounds'] < 1 or len(set(runs.values())) != plan['rounds'] * 2:
        raise ValueError('Missing or duplicate trial UUIDs')
    pairs, errors, conditions = [], {}, None
    for i in range(1, plan['rounds'] + 1):
        pair, pair_state = {}, None
        for variant in (reference, 'tuned'):
            name = f'r{i}-{variant}'
            path = out / f'{name}.json'
            try:
                state, values = metrics(json.loads(path.read_text()), runs[name])
                if not path.with_suffix('.png').is_file() or not (out / (name + '-home.png')).is_file():
                    raise ValueError('Missing browser capture')
                if pair_state is not None and state != pair_state:
                    raise ValueError(f'Different desktop or prompt state {state}')
                pair_state = state
                pair[variant] = values
            except (ValueError, KeyError, OSError, TypeError) as exc:
                errors[name] = str(exc)
        if len(pair) == 2:
            if conditions is not None and conditions != pair_state:
                errors[f'r{i}'] = f'Inconsistent desktop or prompt across rounds {pair_state}'
                continue
            conditions = pair_state
            pairs.append(dict(round=i, **pair))
    summary = summarize(pairs, reference) if pairs else {}
    write(out / 'summary.json', dict(conditions=conditions, pairs=pairs, errors=errors, summary=summary))
    label = 'Prior TUNED' if reference == 'prior' else 'PATHS'
    for key, row in summary.items():
        print(f"{key:14} {label} {row[reference + '_ms']:.2f} ms  TUNED {row['tuned_ms']:.2f} ms  "
              f"saved {row['time_saved_pct']:+.2f}%")
    if errors:
        raise ValueError(f'Incomplete results: {errors}')


def benchmark(args):
    udid = str(uuid.UUID(args.udid)).upper()
    devices = json.loads(sim('list', 'devices', 'booted', '-j'))['devices']
    match = [(runtime, entry['deviceTypeIdentifier']) for runtime, group in devices.items()
             for entry in group if entry['udid'] == udid and entry['state'] == 'Booted'
             and 'iPad' in entry.get('deviceTypeIdentifier', '')]
    if not match:
        raise ValueError('Select a booted iPad simulator')
    temporary_folder(udid)
    reference = 'prior' if args.prior else 'paths'
    apps = {reference: (args.prior or args.paths).resolve(), 'tuned': args.tuned.resolve()}
    hashes = {v: identify(app, v) for v, app in apps.items()}
    if hashes[reference] == hashes['tuned']:
        raise ValueError('Reference and candidate are identical')
    if args.first and args.first not in apps:
        raise ValueError(f'Choose --first {reference} or --first tuned')
    order = (reference, 'tuned') if args.first != 'tuned' else ('tuned', reference)
    trials = []
    for i in range(1, args.rounds + 1):
        for variant in order:
            trials.append(dict(name=f'r{i}-{variant}', variant=variant, run=str(uuid.uuid4()).upper()))
        order = order[::-1]
    args.out.mkdir(parents=True)
    print(args.out, flush=True)
    write(args.out / 'plan.json', dict(runtime=match[0][0], model=match[0][1], sha256=hashes, offline=True,
                                       rounds=args.rounds, trials=trials))
    installed = None
    for item in trials:
        name, run, variant = item['name'], item['run'], item['variant']
        if variant != installed:
            sim('install', udid, apps[variant])
            tmp = temporary_folder(udid)
            installed = variant
        path = args.out / (name + '.json')
        print(name, flush=True)
        try:
            collect(udid, tmp, run, path)
            state, values = metrics(json.loads(path.read_text()), run)
            print(state, {k: round(v, 2) for k, v in values.items()}, flush=True)
        except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as exc:
            if not path.exists():
                write(path, dict(run=run, status=str(exc)))
            print(name, 'failed', exc, flush=True)
    analyze(args.out)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--analyze', type=Path, help='recompute summary from saved trials only')
    parser.add_argument('--udid', help='UUID of an already booted iPad simulator')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--prior', type=Path, help='use an earlier TUNED simulator .app in place of PATHS')
    for variant in VARIANTS:
        folder = BUILD / (variant.title() + 'SimBuild') / 'Build/Products/Debug-iphonesimulator'
        target = group if variant == 'paths' else parser
        target.add_argument('--' + variant, type=Path, default=folder / 'Neo98.app')
    parser.add_argument('--out', type=Path, help='new directory for timings and browser captures')
    parser.add_argument('--rounds', type=int, default=2)
    parser.add_argument('--first', choices=(*VARIANTS, 'prior'))
    args = parser.parse_args()
    os.umask(0o077)
    try:
        if args.analyze:
            analyze(args.analyze)
        elif not args.udid:
            parser.error('Supply --udid for a booted test iPad')
        elif args.rounds < 1:
            parser.error('Choose at least one round')
        else:
            if not args.out:
                args.out = BUILD / 'tci-lab' / ('browser-' + str(time.time_ns()))
            benchmark(args)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.error(str(error))
