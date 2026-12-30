#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Profile the local Direct3D 7 demo on a throwaway copy of one iPad system."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import uuid

from ipad_browser import release_display
from ipad_mark import IPad, RunReader
from simulator import BUNDLE, BUILD, container, device, drive, sha, sim


class DemoSimulator(RunReader):
    """Use the installed app and the same reports on a named QA iPad."""
    def __init__(self, udid):
        details = device(udid)
        self.name, self.os = details['model'], details['runtime']
        self.app = Path(sim('get_app_container', udid, BUNDLE, 'app'))
        self.root = container(udid)
        if not (drive(self.root) / 'N98TEST/DEMO3D.EXE').is_file():
            raise ValueError('Import a QA system prepared with --checks')

    def pull(self, source):
        try:
            return (self.root / source).read_bytes()
        except FileNotFoundError as exc:
            raise RuntimeError('Missing simulator report ' + source) from exc


BRIDGE_COUNTERS = (
    'bind_requests', 'bind_changes', 'vertex_offsets', 'uniform_requested', 'uniform_written',
    'texture_misses', 'source_checks', 'source_matches', 'color_downloads', 'depth_downloads',
    'display_wait_us', 'depth_wait_us',
)


def metrics(data):
    # The first sample is during boot. Discard the first rendered interval too.
    rows = list(csv.DictReader(data.decode('ascii').splitlines()))
    if (not data.endswith(b'\n') or len(rows) < 4 or not rows[-1].get('display_us')
            or any(None in row or None in row.values() for row in rows)):
        raise ValueError('Not enough complete samples')
    errors = int(rows[-1]['errors'])
    rows = [row for row in rows if int(row['presents']) > 0]
    if len(rows) < 3:
        raise ValueError('No sustained Direct3D output')

    def delta(key):
        values = [float(r[key]) for r in rows]
        if any(not math.isfinite(v) or v < 0 for v in values) or values != sorted(values):
            raise ValueError('Invalid counter ' + key)
        return values[-1] - values[0]

    elapsed, presents = delta('seconds'), delta('presents')
    if elapsed < 4 or not presents or not delta('submitted'):
        raise ValueError('Incomplete frame interval')
    summary = dict(seconds=elapsed, presents=int(presents), presents_per_second=presents / elapsed)
    for key in ('engine_us', 'draw_us', 'wait_us', 'display_us', 'gpu_us', 'submitted', 'tnl_primitives', 'dxt'):
        summary[key + '_per_present'] = delta(key) / presents
    # Earlier profiles have no bridge counters. Do not turn missing fields
    # into zero waits or claim cache hits that were never measured.
    if any(key in rows[0] for key in BRIDGE_COUNTERS):
        if not all(key in rows[0] for key in BRIDGE_COUNTERS):
            raise ValueError('Incomplete Metal counters')
        bridge = {key: delta(key) for key in BRIDGE_COUNTERS}
        for key, value in bridge.items():
            summary[key + '_per_present'] = value / presents
        for kind, requested, sent in (('bindings', 'bind_requests', 'bind_changes'),
                                     ('uniform_bytes', 'uniform_requested', 'uniform_written')):
            if bridge[sent] > bridge[requested]:
                raise ValueError('Inconsistent Metal counters for ' + kind)
            if bridge[requested]:
                summary[kind + '_skipped_ratio'] = 1 - bridge[sent] / bridge[requested]
    for key in ('shared', 'resident', 'copies', 'timed', 'completed'):
        summary[key] = int(delta(key))
    # Report GPU failures even during initialisation.
    summary['errors'] = errors
    return summary


def delivery_metrics(data, run, uncapped):
    """Time between frame deliveries, excluding five seconds of warmup."""
    timing = json.loads(data)
    if timing.get('run') != run or timing.get('uncapped') is not uncapped:
        raise ValueError('Wrong demo run or pacing mode')
    if timing.get('status', 'ok') != 'ok':
        raise ValueError('Demo did not complete successfully')
    times = timing['seconds']
    if (not isinstance(times, list) or not times or any(not isinstance(t, (int, float)) or
            isinstance(t, bool) or not math.isfinite(t) or t < 0 for t in times)
            or any(a >= b for a, b in zip(times, times[1:]))):
        raise ValueError('Invalid delivery timestamps')
    ticks = [t for t in times if t - times[0] >= 5]
    if len(ticks) < 3 or ticks[-1] - ticks[0] < 4:
        raise ValueError('Not enough delivered frames after warmup')
    gaps = sorted((b - a) * 1000 for a, b in zip(ticks, ticks[1:]))
    elapsed = ticks[-1] - ticks[0]
    report = dict(delivery_seconds=elapsed, delivery_count=len(times),
                  delivery_count_after_warmup=len(ticks), deliveries_per_second=len(gaps) / elapsed,
                  gap_ms_p50=gaps[math.ceil(0.50 * len(gaps)) - 1],
                  gap_ms_p95=gaps[math.ceil(0.95 * len(gaps)) - 1],
                  gap_ms_p99=gaps[math.ceil(0.99 * len(gaps)) - 1],
                  gap_ms_max=gaps[-1], gaps_over_25ms=sum(g > 25 for g in gaps),
                  gaps_over_50ms=sum(g > 50 for g in gaps))
    for key in ('direct_frames', 'pool_misses'):
        if key in timing:
            value = timing[key]
            if type(value) is not int or value < 0:
                raise ValueError('Invalid delivery counter ' + key)
            report[key] = value
    if 'samples' in timing:
        report.update(sample_metrics(timing['samples']))
    return report


def sample_metrics(samples):
    def valid(value):
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            return False
        try:
            return math.isfinite(value)
        except OverflowError:
            return False

    keys = ('at_ms', 'thermal', 'battery', 'power', 'brightness', 'cpu_ms')
    if not isinstance(samples, list) or len(samples) < 2:
        raise ValueError('Not enough demo energy samples')
    previous = None
    for row in samples:
        if not isinstance(row, dict) or not all(valid(row.get(key)) for key in keys):
            raise ValueError('Invalid demo energy sample')
        if (row['thermal'] not in range(4) or row['power'] not in range(4)
                or not (row['battery'] == -1 or 0 <= row['battery'] <= 1)
                or not 0 <= row['brightness'] <= 1 or row['at_ms'] < 0 or row['cpu_ms'] < 0):
            raise ValueError('Invalid demo energy measurement')
        if row['thermal'] >= 2:
            raise ValueError('Thermal state is too high for demo measurement')
        if previous is not None and (row['at_ms'] <= previous['at_ms'] or row['cpu_ms'] < previous['cpu_ms']):
            raise ValueError('Invalid or regressing demo energy counters')
        previous = row
    first, last = samples[0], samples[-1]
    return dict(sample_count=len(samples), thermal_min=min(row['thermal'] for row in samples),
                thermal_max=max(row['thermal'] for row in samples), battery_start=first['battery'],
                battery_end=last['battery'], power_start=first['power'], power_end=last['power'],
                brightness_min=min(row['brightness'] for row in samples),
                brightness_max=max(row['brightness'] for row in samples),
                cpu_pct=100 * (last['cpu_ms'] - first['cpu_ms']) / (last['at_ms'] - first['at_ms']))


def read_demo(ipad, run, out, uncapped=True, *, machine=None):
    # The app stops this workload after 35 seconds. Collect the texture from
    # within the app, never a recording or screenshot of the iPad itself.
    state = json.loads(ipad.pull('tmp/Neo98Device.json'))
    if (state.get('run') != run or not state.get('testCopy')
            or (machine is None and state.get('systems') != 1)
            or (machine is not None and (state.get('systems', 0) < 1 or state.get('id') != machine))
            or 'demo3d' not in state.get('programs', [])):
        raise ValueError('Expected a matching isolated test run')
    if state.get('phase') != 'stopped':
        raise ValueError('Wait for the demo to finish, then use --collect')
    times = ipad.pull(f'tmp/{run}-demo-frames.json')
    cadence = delivery_metrics(times, run, uncapped)
    (out / 'frames.json').write_bytes(times)
    frame = ipad.pull(f'tmp/{run}.png')
    if (frame[:16] != b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR' or len(frame) < 24
            or struct.unpack('>II', frame[16:24]) != (1024, 768)):
        raise ValueError('Expected the demo at 1024x768')
    (out / 'demo.png').write_bytes(frame)
    data = ipad.pull(f'tmp/{run}.csv')
    (out / 'profile.csv').write_bytes(data)
    report = dict(model=ipad.name, runtime=ipad.os, physical_ipad=isinstance(ipad, IPad),
                  host_sha256=sha(ipad.app / 'Neo98'), display_path=state.get('displayPath'),
                  resolution=[1024, 768], detail=2, uncapped=uncapped, **metrics(data), **cadence)
    if report['errors'] or not report['tnl_primitives_per_present'] or not report['resident']:
        raise ValueError('Check the GPU or display path in profile.csv')
    return report


def collect(ipad, run, out, uncapped=True, *, machine=None, dim=False):
    try:
        report = read_demo(ipad, run, out, uncapped, machine=machine)
    finally:
        if dim:
            release_display(ipad, out)
    (out / 'summary.json').write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    print(json.dumps(report, indent=2, allow_nan=False))


def launch_options(run, paced, machine, dim, flutter_texture):
    env = dict(NEO98_TEST_RUN=run, NEO98_PROFILE='1')
    flags = ['--test-start', '--test-copy', '--test-demo', '--test-50']
    if not paced:
        env['NEO98_UNCAPPED'] = '1'
    if machine is not None:
        flags.extend(['--test-inspect', '--test-machine=' + machine])
    if dim:
        flags.append('--test-dim')
    if flutter_texture:
        env['NEO98_FLUTTER_TEXTURE'] = '1'
    return flags, env


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True)
    parser.add_argument('--app', type=Path, help='local copy of the installed physical test app')
    parser.add_argument('--simulator', action='store_true', help='use an explicitly selected booted QA simulator')
    parser.add_argument('--machine', help='UUID of the installed physical iPad Windows system')
    parser.add_argument('--paced', action='store_true', help='retain guest vsync and the normal frame clock')
    parser.add_argument('--dim', action='store_true', help='dim and restore the physical iPad display')
    parser.add_argument('--flutter-texture', action='store_true', help='use Flutter texture rendering')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--collect', action='store_true', help='read the last run without launching the app')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        machine = str(uuid.UUID(args.machine)).upper() if args.machine is not None else None
        if args.simulator:
            if args.app is not None or machine is not None or args.dim:
                raise ValueError('The simulator uses its installed app and single system without display dimming')
            ipad = DemoSimulator(args.device)
            if args.out.resolve().is_relative_to(ipad.root.resolve()):
                raise ValueError('Write results outside the simulator container')
        else:
            ipad = IPad(args.device, args.app or BUILD / 'PhysicalBuild/Build/Products/Release-iphoneos/Neo98.app')
        if args.collect:
            run = str(uuid.UUID((args.out / 'run.txt').read_text().strip())).upper()
        else:
            if b'-demo-frames.json' not in (ipad.app / 'Neo98').read_bytes():
                raise ValueError('Build and install the current app with NEO98_DEVICE_TESTS=YES')
            args.out.mkdir(parents=True)
            run = str(uuid.uuid4()).upper()
            (args.out / 'run.txt').write_text(run + '\n')
            flags, env = launch_options(run, args.paced, machine, args.dim, args.flutter_texture)
            if args.simulator:
                parent = {k: v for k, v in os.environ.items() if not k.startswith('SIMCTL_CHILD_NEO98_')}
                parent.update({'SIMCTL_CHILD_' + k: v for k, v in env.items()})
                sim('launch', '--terminate-running-process', args.device, BUNDLE, *flags, env=parent)
            else:
                ipad.command('process', 'launch', '--terminate-existing', '--environment-variables',
                             json.dumps(env), launch=[ipad.bundle, '--', *flags])
            try:
                ipad.wait_for_copy(run, ('demo3d',), machine=machine)
                for state in ipad.run_states(run, 75, can_collect=True):
                    if machine is not None and state.get('id') != machine:
                        raise ValueError('Unexpected Windows system')
                    if state['phase'] == 'stopped':
                        break
            except (OSError, KeyError, TypeError, ValueError, RuntimeError, subprocess.CalledProcessError):
                if args.dim:
                    release_display(ipad, args.out)
                raise
        collect(ipad, run, args.out, uncapped=not args.paced, machine=machine, dim=args.dim)
    except (OSError, KeyError, TypeError, ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
