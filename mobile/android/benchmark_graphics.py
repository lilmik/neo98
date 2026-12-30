#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Paired Android graphics trials with one FEX QA APK and disposable drives."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import statistics
import struct
import subprocess

from benchmark import Tablet, check_build, offline_page, verify_boot_trace

BASELINE = {'grid': 'software', 'layers': 'software', 'palette': 'software', 'demo': 'readback',
            'still': 'readback', 'rgb555': 'readback', 'browser': 'software'}
COUNTERS = ('frames', 'copied', 'retries', 'draws', 'resident', 'ram', 'readbacks')
STAGES = ('wait', 'upload', 'window', 'commands', 'present')
CONTROLS = {'converted': 'converted', 'unmerged': 'unmerged', 'full': 'full', 'both-off': 'unmerged full',
            'serial': 'serial', 'rebind': 'rebind'}


def check_fixture(path: Path, scene='grid') -> None:
    data = path.read_bytes()
    if len(data) < 64 or data[:2] != b'MZ':
        raise ValueError('Expected the standalone x86 Win98 grid fixture')
    if scene == 'layers' and any(marker not in data for marker in (b'N98layers hal', b'N98layers rgb')):
        raise ValueError('Rebuild the grid fixture with the alpha layers scene')
    if scene == 'palette' and b'N98palette' not in data:
        raise ValueError('Rebuild the fixture with the 8-bit DirectDraw scene')
    if scene == 'rgb555' and b'N98rgb555 hal' not in data:
        raise ValueError('Rebuild the fixture with the 16-bit RGB555 scene')
    pe = struct.unpack_from('<I', data, 60)[0]
    if (pe + 26 > len(data) or data[pe:pe + 6] != b'PE\0\0\x4c\x01'
            or data[pe + 24:pe + 26] != b'\x0b\x01'
            or any(marker not in data for marker in (b'N98sceneClass', b'N98scene hal', b'N98scene rgb'))):
        raise ValueError('Expected the standalone x86 Win98 grid fixture')


def order_for(scene, first, index, control=None):
    paths = [control or BASELINE[scene], 'direct']
    if (first == 'direct') != bool(index % 2):
        paths.reverse()
    return paths


def trial_mode(scene, path, rate, seconds, control=None):
    route = 'direct' if path in CONTROLS else path
    mode = f'{scene} {route} {rate} {seconds}'
    # Serial is already the default. Only this experiment should allocate
    # the optional second RAM upload on the direct side of the comparison.
    if control == 'serial':
        if path == 'direct':
            mode += ' overlap'
    elif path in CONTROLS:
        mode += ' ' + CONTROLS[path]
    return route, mode


def verify_screenshot(path: Path):
    with path.open('rb') as stream:
        header = stream.read(24)
        trailer = b''
        if len(header) == 24:
            stream.seek(-12, 2)
            trailer = stream.read()
    if (len(header) != 24 or header[:16] != b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR'
            or struct.unpack_from('>II', header, 16) != (2560, 1600)
            or trailer != b'\x00\x00\x00\x00IEND\xaeB`\x82'):
        raise RuntimeError('Missing project tablet screenshot')


def compare_images(program, scene, directory, baseline, pair):
    paths = [directory / f'{pair:02d}-{name}' / 'final.png' for name in (baseline, 'direct')]
    result = subprocess.run([program.resolve(), scene, *paths], capture_output=True, text=True)
    line = result.stdout.strip()
    if result.returncode or not line.startswith(scene + ' pixels='):
        raise RuntimeError(f'Pair {pair} pixel check failed: {line} {result.stderr.strip()}')
    fields = dict(field.split('=', 1) for field in line.split()[1:])
    if baseline in ('unmerged', 'full', 'both-off', 'rebind', 'serial') and int(fields['max']) != 0:
        raise RuntimeError(f'Pair {pair} optimization changed pixels: {line}')
    print(line, flush=True)
    return fields


def nonnegative(row, fields):
    if any(type(row.get(key)) is not int or row[key] < 0 for key in fields):
        raise RuntimeError('Missing or invalid trial counters')


def verify_path(row, scene, path):
    nonnegative(row, COUNTERS)
    if row['frames'] <= 0 or row['copied'] > row['frames']:
        raise RuntimeError('Invalid frame counters')
    renderer = row.get('renderer', '')
    if row.get('presentation_fallback') is not False:
        raise RuntimeError('A synchronized CPU presentation fallback was logged')
    if path == 'software':
        if (renderer.startswith('Renderer Vulkan:') or row['copied'] != row['frames']
                or any(row[key] for key in ('draws', 'resident', 'ram', 'readbacks'))):
            raise RuntimeError('Software path was not isolated')
        return
    if not renderer.startswith('Renderer Vulkan:'):
        raise RuntimeError('Vulkan renderer not confirmed')
    if path == 'readback':
        if (row['copied'] != row['frames'] or row['draws'] == 0 or row['readbacks'] == 0
                or row['resident'] or row['ram']):
            raise RuntimeError('GPU rendering with CPU presentation not confirmed')
        return
    if (not renderer.endswith('Android presentation available') or row['copied']
            or row['resident'] + row['ram'] < row['frames']):
        raise RuntimeError('Direct Vulkan presentation not confirmed')
    if scene in ('browser', 'palette'):
        if row['ram'] == 0:
            raise RuntimeError('Vulkan presentation of RAM frames not confirmed')
    elif row['resident'] != row['frames'] or row['draws'] == 0 or row['readbacks'] or row['ram']:
        raise RuntimeError('Direct presentation of resident GPU frames not confirmed')


def verify_trial(row, scene, path, rate, seconds):
    if row.get('status') != 'ok' or row.get('path') != path:
        raise RuntimeError('Incorrect trial status or path')
    verify_path(row, scene, path)
    if scene == 'browser':
        nonnegative(row, ('shell_ms', 'boot_ms', 'title_ms', 'home_ms', 'page_ms', 'js_ms',
                          'layout_ms', 'scroll_ms', 'boot_cpu_ms', 'home_cpu_ms', 'page_cpu_ms',
                          'submit_us'))
        if (row['engine'] != 'fex' or row['desktop'] != [1280, 800] or row['home'] != row['desktop']
                or not 0 < row['shell_ms'] <= row['boot_ms'] or not 0 < row['title_ms'] <= row['home_ms']
                or not row['page_ms'] or row['checksum'] != 58887 or row['scroll_y'] != 768):
            raise RuntimeError('Incorrect RetroZilla trial result')
        verify_boot_trace(row)
        return
    nonnegative(row, ('startup_us', 'wall_us', 'cpu_us', 'submit_us', 'p95_us', 'max_us',
                      'guest_frames', 'flips', 'paced', 'updates', 'batches', 'skipped',
                      'pipelines', 'uploads', 'blits', 'descriptors'))
    if (row.get('scene') != scene or row.get('pace') != rate or row['guest_frames'] == 0
            or row['wall_us'] < seconds * 1_000_000
            or not 0 < row['p95_us'] <= row['max_us'] <= row['wall_us']
            or row['submit_us'] > row['wall_us']):
        raise RuntimeError('Invalid scene measurements')
    if 'extra_ram_bytes' in row:
        nonnegative(row, ('alternate_ram', 'extra_ram_bytes'))
        if (row['alternate_ram'] > row['ram'] or row['extra_ram_bytes'] > 8 * 1024 * 1024
                or (row['alternate_ram'] and not row['extra_ram_bytes'])):
            raise RuntimeError('Unexpected size or use of the second RAM upload')
    if 'gpu_us' in row:
        nonnegative(row, ('late_frames', 'late_us', 'late_submit_us'))
        for key in ('gpu_us', 'late_gpu_us'):
            nonnegative(row[key], STAGES)
        n, late = row['frames'], row['late_frames']
        # Stage totals are rounded once, submit time is truncated for each frame.
        if (late > n or row['late_us'] > row['wall_us'] or row['late_us'] < late * 20001 or
                row['late_submit_us'] > row['submit_us'] or
                sum(row['gpu_us'][k] for k in STAGES) > row['submit_us'] + n or
                sum(row['late_gpu_us'][k] for k in STAGES) > row['late_submit_us'] + late or
                any(row['late_gpu_us'][k] > row['gpu_us'][k] for k in STAGES)):
            raise RuntimeError('Inconsistent presentation breakdown')


def metrics(row, scene):
    values = {key: row[key] for key in COUNTERS}
    if scene == 'browser':
        for key in ('boot_ms', 'home_ms', 'page_ms', 'boot_cpu_ms', 'home_cpu_ms', 'page_cpu_ms',
                    'js_ms', 'layout_ms', 'scroll_ms'):
            values[key] = row[key]
        values['timed_total_ms'] = sum(row[key] for key in ('boot_ms', 'home_ms', 'page_ms'))
        values['timed_cpu_ms'] = sum(row[key] for key in ('boot_cpu_ms', 'home_cpu_ms', 'page_cpu_ms'))
        values['submit_ms_per_delivery'] = row['submit_us'] / (1000 * row['frames'])
        return values
    duration = row['wall_us'] / 1_000_000
    values.update(delivery_fps=row['frames'] / duration,
                  guest_fps=row['guest_frames'] / duration,
                  cpu_ms_per_delivery=row['cpu_us'] / (1000 * row['frames']),
                  submit_ms_per_delivery=row['submit_us'] / (1000 * row['frames']),
                  process_cpu_ms=row['cpu_us'] / 1000,
                  startup_ms=row['startup_us'] / 1000,
                  wall_ms=row['wall_us'] / 1000,
                  p95_ms=row['p95_us'] / 1000,
                  max_ms=row['max_us'] / 1000)
    for key in ('flips', 'paced', 'updates', 'guest_frames', 'batches', 'skipped',
                'pipelines', 'uploads', 'blits', 'descriptors'):
        values[key] = row[key]
    for key in ('merged_draws', 'direct_tnl', 'direct_screen', 'texture_hits', 'dp2_reuse',
                'alternate_ram', 'extra_ram_bytes', 'binding_writes', 'binding_skips'):
        values[key] = row.get(key, 0)
    values['driver_draws_per_guest_frame'] = (row['draws'] - values['merged_draws']) / row['guest_frames']
    if 'gpu_us' in row:
        values['above_20ms_percent'] = 100 * row['late_frames'] / row['frames']
        for k in STAGES:
            values[f'{k}_ms_per_delivery'] = row['gpu_us'][k] / (1000 * row['frames'])
    return values


def summarize(pairs, scene, control=None):
    baseline = control or BASELINE[scene]
    samples = [{path: metrics(row, scene) for path, row in pair.items()} for pair in pairs]
    fields = samples[0][baseline].keys()
    medians = {path: {key: statistics.median(sample[path][key] for sample in samples)
                      for key in fields}
               for path in (baseline, 'direct')}
    changes = {}
    for key in fields:
        if all(sample[baseline][key] > 0 for sample in samples):
            changes[key] = statistics.median(100 * (sample['direct'][key] / sample[baseline][key] - 1)
                                              for sample in samples)
    return {'medians': medians, 'paired_change_percent': changes}


def check_control(pair, control):
    if not control:
        return
    if control == 'serial' and pair[control].get('extra_ram_bytes'):
        raise RuntimeError('Serial control allocated the second RAM upload')
    if control == 'rebind':
        for row in pair.values():
            nonnegative(row, ('binding_writes',))
            if not row['binding_writes']:
                raise RuntimeError('No Vulkan draw bindings were measured')
    keys = {'unmerged': ('merged_draws',), 'full': ('dp2_reuse',), 'serial': ('alternate_ram',),
            'rebind': ('binding_skips',),
            'converted': ('direct_tnl', 'direct_screen')}
    for flag in CONTROLS[control].split():
        for row in pair.values():
            nonnegative(row, keys[flag])
        if (any(pair[control][key] for key in keys[flag])
                or not any(pair['direct'][key] for key in keys[flag])):
            raise RuntimeError(f'The scene did not exercise the requested comparison: {flag}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True)
    parser.add_argument('--page-size', type=int, choices=(4096, 16384), default=4096)
    parser.add_argument('--apk', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True, help='New directory for private results')
    parser.add_argument('--rounds', type=int, choices=range(1, 13), default=4)
    parser.add_argument('--seconds', type=int, choices=range(3, 61), default=12,
                        help='Timed graphics interval (browser runs its fixed offline page)')
    parser.add_argument('--scene', required=True, choices=tuple(BASELINE))
    parser.add_argument('--fixture', type=Path, help='Grid fixture from tests/build_scene.py')
    parser.add_argument('--compare', type=Path, help='Path to tests/compare_graphics.c executable for static areas')
    parser.add_argument('--uncapped', action='store_true')
    parser.add_argument('--first', choices=('direct', 'baseline'), default='baseline')
    parser.add_argument('--control', choices=tuple(CONTROLS),
                        help='Use direct Vulkan with selected optimizations disabled as the baseline')
    args = parser.parse_args()
    if (args.scene in ('grid', 'layers', 'palette', 'rgb555')) != bool(args.fixture):
        parser.error('--fixture is required for grid, layers, palette and rgb555 only')
    if args.scene == 'browser' and args.uncapped:
        parser.error('Browser only supports paced presentation')
    if args.control == 'serial' and args.scene != 'palette':
        parser.error('Use the palette scene to compare single and double buffering')
    if args.control and args.control != 'serial' and args.scene in ('browser', 'palette'):
        parser.error('Vertex and batching controls require a 3D scene')
    if args.compare and (not args.compare.is_file() or args.scene == 'demo'):
        parser.error('Use a built comparator and a static scene. Use still for the 3D demo.')
    if args.fixture:
        check_fixture(args.fixture, args.scene)
    if args.scene == 'browser':
        offline_page()
    check_build(args.apk, 'fex', graphics=True)
    tablet = Tablet(args.serial, args.page_size)
    args.out.mkdir(parents=True, exist_ok=False)
    tablet.stop()
    tablet.run('install', '-r', str(args.apk))
    rate = 'uncapped' if args.uncapped else 'paced'
    pairs, pixels = [], []
    for index in range(args.rounds):
        pair = {}
        for path in order_for(args.scene, args.first, index, args.control):
            directory = args.out / f'{index + 1:02d}-{path}'
            directory.mkdir()
            screenshot = directory / 'final.png'
            print(f'Pair {index + 1} / {path}', flush=True)
            route, mode = trial_mode(args.scene, path, rate, args.seconds, args.control)
            load = os.getloadavg()[0] if hasattr(os, 'getloadavg') else None
            row = tablet.trial(args.apk, screenshot, boot_only=args.scene != 'browser', graphics=mode,
                               fixture=args.fixture, install=False)
            if load is not None:
                row['host_load_1m'] = [load, os.getloadavg()[0]]
            (directory / 'raw.json').write_text(json.dumps(row, indent=2) + '\n')
            print(json.dumps(row), flush=True)
            verify_trial(row, args.scene, route, rate, args.seconds)
            verify_screenshot(screenshot)
            pair[path] = row
        check_control(pair, args.control)
        if args.compare:
            pixels.append(compare_images(args.compare, args.scene, args.out,
                                         args.control or BASELINE[args.scene], index + 1))
        pairs.append(pair)
    summary = dict(scene=args.scene, pace=rate, seconds=None if args.scene == 'browser' else args.seconds,
                   page_size=tablet.pages, rounds=args.rounds, first=args.first,
                   control=args.control, **summarize(pairs, args.scene, args.control))
    if pixels:
        summary['pixel_checks'] = pixels
    output = json.dumps(summary, indent=2) + '\n'
    (args.out / 'summary.json').write_text(output)
    print(output, end='')


if __name__ == '__main__':
    main()
