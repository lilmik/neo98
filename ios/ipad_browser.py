#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure one RetroZilla first launch on a temporary copy on a signed test iPad or iPhone."""
import argparse
import json
import math
import os
from pathlib import Path
import plistlib
import struct
import time
import uuid

from ipad_mark import IPad
from simulator import sha


def release_display(ipad, out):
    """Ask this run only to restore brightness before replacing the app."""
    try:
        run = str(uuid.UUID((out / 'run.txt').read_text().strip())).upper()
    except (OSError, ValueError, AttributeError) as exc:
        raise ValueError('Missing or invalid display restore run ID') from exc
    try:
        ipad.command('copy', 'to', *ipad.domain, '--source', str(out / 'run.txt'),
                     '--destination', f'tmp/{run}-release')
    except RuntimeError as exc:
        raise ValueError('Could not request display restoration from the device') from exc
    for attempt in range(6):
        try:
            raw = ipad.pull(f'tmp/{run}-restored.json')
        except RuntimeError as exc:
            if attempt == 5:
                raise ValueError('Timed out waiting for the display restore receipt') from exc
            time.sleep(1)
            continue
        try:
            ack = json.loads(raw)
            original, restored = ack['original'], ack['restored']

            def valid_brightness(value):
                if isinstance(value, bool) or not isinstance(value, (int, float)):
                    return False
                try:
                    return math.isfinite(value) and 0 <= value <= 1
                except OverflowError:
                    return False

            if (not isinstance(ack, dict) or ack.get('run') != run
                    or not valid_brightness(original) or not valid_brightness(restored)
                    or abs(original - restored) > 0.02):
                raise ValueError
        except (ValueError, TypeError, KeyError, json.JSONDecodeError) as exc:
            raise ValueError('Display restore receipt is invalid. Check brightness before continuing') from exc
        else:
            (out / 'restored.json').write_text(json.dumps(ack) + '\n')
            return 'Display restored'


def energy_summary(result):
    def number(value):
        if not isinstance(value, (int, float)) or isinstance(value, bool):
            return False
        try:
            return math.isfinite(value)
        except OverflowError:
            return False

    try:
        samples = result['samples']
        startup = result['startup_us']
    except (KeyError, TypeError) as exc:
        raise ValueError('Missing energy measurement data') from exc
    if not isinstance(samples, list) or not samples:
        raise ValueError('Missing energy samples')
    by_marker = {}
    previous = None
    numeric = ('at_ms', 'cpu_ms', 'thermal', 'battery', 'brightness', 'power', 'frames', 'pumps',
               'sleeps', 'audio', 'shared', 'resident', 'copies', 'unchanged', 'engine_us',
               'display_us', 'display_wait_us', 'worker_us', 'main_us', 'direct_frames',
               'pool_misses')
    cumulative = ('at_ms', 'cpu_ms', 'frames', 'pumps', 'sleeps', 'audio', 'shared', 'resident',
                  'copies', 'unchanged', 'engine_us', 'display_us', 'display_wait_us',
                  'worker_us', 'main_us', 'direct_frames', 'pool_misses')
    for sample in samples:
        if not isinstance(sample, dict):
            raise ValueError('Invalid energy sample')
        if any(key in sample and not number(sample[key]) for key in numeric):
            raise ValueError('Non-finite energy measurement')
        thermal = sample.get('thermal')
        if isinstance(thermal, bool) or thermal not in range(4):
            raise ValueError('Invalid thermal measurement')
        if thermal >= 2:
            raise ValueError('Thermal state is too high for energy measurements')
        marker = sample.get('marker')
        if marker != 'tick':
            if not isinstance(marker, str) or marker in by_marker:
                raise ValueError('Missing or duplicate energy stage marker')
            by_marker[marker] = sample
        if previous is not None:
            for key in cumulative:
                if key in previous and key in sample and sample[key] < previous[key]:
                    raise ValueError('Regressing cumulative counter ' + key)
        previous = sample
    try:
        startup_values = [startup[key] for key in ('mount', 'fonts', 'registry', 'replay', 'setup', 'video', 'start')]
    except (KeyError, TypeError) as exc:
        raise ValueError('Missing startup measurements') from exc
    if (not all(number(v) and v >= 0 for v in startup_values)
            or startup['registry'] < startup['replay'] or startup['start'] <= 0):
        raise ValueError('Invalid system measurements')
    timings = {}
    required = ('at_ms', 'cpu_ms', 'frames', 'pumps', 'sleeps', 'audio', 'shared', 'resident',
                'copies', 'unchanged', 'engine_us', 'display_us', 'display_wait_us')
    optional = ('worker_us', 'main_us', 'direct_frames', 'pool_misses')
    for label in ('idle', 'pointer', 'home', 'browser'):
        try:
            begin, end = by_marker[label + '_begin'], by_marker[label + '_end']
        except KeyError as exc:
            raise ValueError('Missing energy stage ' + label) from exc
        if begin.keys() & set(optional) != end.keys() & set(optional):
            raise ValueError('Incomplete optional counters for ' + label)
        keys = required + tuple(key for key in optional if key in begin)
        if not all(key in begin and key in end for key in required):
            raise ValueError('Missing counters for ' + label)
        if any(not number(begin[key]) or not number(end[key]) or end[key] < begin[key] for key in keys):
            raise ValueError('Invalid or regressing counters for ' + label)
        row = {key: end[key] - begin[key] for key in keys}
        if not row['at_ms'] > 0:
            raise ValueError('Invalid counters for ' + label)
        row['cpu_pct'] = row['cpu_ms'] * 100 / row['at_ms']
        timings[label] = row
    return timings


def measure(ipad, machine, out, collect=False, local_page=False, energy=False, dim=False,
            plane_pool=None, flutter_texture=False):
    if (plane_pool is not None or flutter_texture) and not energy:
        raise ValueError('Plane pool and Flutter texture options require --energy')
    if plane_pool is not None and (isinstance(plane_pool, bool) or plane_pool not in range(3, 7)):
        raise ValueError('Plane pool must be between 3 and 6')
    machine = str(uuid.UUID(machine)).upper()
    build = plistlib.loads((ipad.app / 'Info.plist').read_bytes())['CFBundleVersion']
    apps = ipad.command('info', 'apps', '--bundle-id', ipad.bundle)['apps']
    if len(apps) != 1 or apps[0]['bundleVersion'] != build:
        raise ValueError('Install the matching test build before measuring')
    if collect:
        run = str(uuid.UUID((out / 'run.txt').read_text().strip())).upper()
    else:
        flag = '--test-browser-bench' if local_page else '--test-browser-home'
        if flag.encode() not in (ipad.app / 'Neo98').read_bytes():
            raise ValueError('Build the device app with NEO98_DEVICE_TESTS=YES')
        out.mkdir(parents=True)
        run = str(uuid.uuid4()).upper()
        (out / 'run.txt').write_text(run + '\n')
        env = dict(NEO98_TEST_RUN=run, NEO98_NET_OFFLINE='1')
        options = []
        if energy:
            env['NEO98_PROFILE'] = '1'
            options.append('--test-energy')
            if dim:
                options.append('--test-dim')
            if plane_pool is not None:
                env['NEO98_PLANE_POOL'] = str(plane_pool)
            if flutter_texture:
                env['NEO98_FLUTTER_TEXTURE'] = '1'
        scale = '--test-classic' if ipad.phone else '--test-50'
        ipad.command('process', 'launch', '--terminate-existing', '--environment-variables',
                     json.dumps(env), launch=[ipad.bundle, '--', '--test-start', scale,
                     '--test-copy', '--test-inspect', flag, *options, '--test-machine=' + machine])
        time.sleep(30 if energy else 12)
    deadline = time.monotonic() + (180 if local_page else 115)
    while True:
        try:
            raw = ipad.pull(f'tmp/{run}-browser.json')
            break
        except RuntimeError as exc:
            if time.monotonic() >= deadline:
                raise ValueError('Report unavailable. Check the iPad and retry with --collect.') from exc
            time.sleep(3)
    result = json.loads(raw)
    if result.get('run') != run or result.get('machine') != machine:
        raise ValueError('Unexpected run or Windows system')
    if result.get('status') != 'ok':
        raise ValueError('Browser check failed: ' + str(result.get('status')))
    if not 0 < result['title_ms'] <= result['home_ms'] or result['home_cpu_ms'] <= 0:
        raise ValueError('Invalid launch times')
    if ('samples' in result) != energy:
        raise ValueError('Unexpected energy measurement mode')
    if energy:
        result['intervals'] = energy_summary(result)
    if ('local_ms' in result) != local_page:
        raise ValueError('Unexpected browser test mode')
    if local_page and (result.get('checksum') != 58887 or result.get('scroll_y') != 768 or
                       any(not result.get(key, 0) > 0 for key in
                           ('local_ms', 'work_cpu_ms', 'js_ms', 'layout_ms', 'scroll_ms'))):
        raise ValueError('Invalid local page result')
    for name in (('home', 'browser') if local_page else ('home',)):
        image = ipad.pull(f'tmp/{run}-{name}.png')
        if (image[:8] != b'\x89PNG\r\n\x1a\n' or len(image) < 24 or
                list(struct.unpack('>II', image[16:24])) != result['desktop']):
            raise ValueError(f'{name} capture did not match the reported resolution')
        (out / f'{name}.png').write_bytes(image)
    result.pop('machine')
    result.update(model=ipad.name, runtime=ipad.os, build=build, sha256=sha(ipad.app / 'Neo98'))
    (out / 'result.json').write_text(json.dumps(result, indent=2, allow_nan=False) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True, help='paired physical iPad or iPhone UDID')
    parser.add_argument('--machine', required=True, help='UUID from the installed Systems directory')
    parser.add_argument('--app', type=Path, required=True, help='installed test .app')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--collect', action='store_true', help='recover a report without relaunching')
    parser.add_argument('--local-page', action='store_true', help='also run offline JS, layout and scrolling')
    parser.add_argument('--energy', action='store_true', help='measure desktop, pointer, CPU and thermal state')
    parser.add_argument('--plane-pool', type=int, choices=range(3, 7), metavar='{3,4,5,6}',
                        help='set the energy test plane pool size')
    parser.add_argument('--flutter-texture', action='store_true',
                        help='enable Flutter texture rendering for the energy test')
    parser.add_argument('--dim', action='store_true', help='dim this test and hold after the report until --release')
    parser.add_argument('--release', action='store_true', help='restore the screen for this --out without relaunching')
    args = parser.parse_args()
    if args.dim and not args.energy:
        parser.error('--dim requires --energy')
    if (args.plane_pool is not None or args.flutter_texture) and not args.energy:
        parser.error('--plane-pool and --flutter-texture require --energy')
    os.umask(0o077)
    try:
        device = IPad(args.device, args.app, allow_phone=True)
        if args.release:
            print(release_display(device, args.out))
        else:
            result = measure(device, args.machine, args.out, args.collect, args.local_page, args.energy,
                             args.dim, args.plane_pool, args.flutter_texture)
            print({k: v for k, v in result.items() if k != 'samples'})
    except (OSError, KeyError, ValueError, RuntimeError) as exc:
        parser.error(str(exc))
