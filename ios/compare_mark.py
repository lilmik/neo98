#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Re-read a set of iPad 3DMark results before comparing the three scales."""
import argparse
import json
from pathlib import Path
import re
import statistics
import struct

from verify_mark import result

SCALES = {'native': 100, '80': 80, '50': 50}
COMMON = ('name', 'model', 'runtime', 'host_sha256', 'flutter_sha256',
          'flutter_engine_sha256', 'executable_sha256', 'system_d3dim700_sha256')


def read_run(folder):
    settings = json.loads((folder / 'settings.json').read_text())
    report = json.loads((folder / 'result.json').read_text())
    data = (folder / '3DMark.log').read_bytes()
    size = report['resolution']
    measured = result(data, size)
    if report != {**settings, **measured}:
        raise ValueError(f'{folder}: report disagrees with log or settings')
    physical = settings.get('physical') is True
    if physical:
        # Verify the native Metal buffers themselves (including padding),
        # independently of the Windows display window and the final image.
        alignment = re.findall(rb'^METAL unified=1 linear_alignment=(\d+)$', data, re.M)
        rows = re.findall(rb'^METAL linear=(\d+x\d+) pitch=(\d+)$', data, re.M)
        width, _ = map(int, size.split('x'))
        if (not measured['metal'].get('borrowed') or len(alignment) != 1 or not int(alignment[0])
                or not rows or any(extent.decode() != size or int(pitch) < width * 4
                                   or int(pitch) % int(alignment[0]) for extent, pitch in rows)):
            raise ValueError(f'{folder}: shared Metal display path was not used')
    elif not measured['metal'].get('staged'):
        raise ValueError(f'{folder}: no simulator texture transfers')
    for name in COMMON:
        value = settings[name]
        if not value or (name.endswith('_sha256') and not re.fullmatch('[0-9a-f]{64}', value)):
            raise ValueError(f'{folder}: invalid {name}')
    local = settings['app_d3dim700_sha256']
    if local is not None and (settings['scale'] != 'native' or not re.fullmatch('[0-9a-f]{64}', local)):
        raise ValueError(f'{folder}: unexpected application-local Direct3D library')
    with (folder / 'result.png').open('rb') as image:
        if image.read(16) != b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR':
            raise ValueError(f'{folder}: missing PNG header')
        dimensions = struct.unpack('>II', image.read(8))
        image.seek(-12, 2)
        if image.read() != b'\0\0\0\0IEND\xaeB\x60\x82':
            raise ValueError(f'{folder}: truncated screenshot')
    if physical:
        # A device test saves its Windows texture, not a full system screenshot.
        if 'x'.join(map(str, dimensions)) != size:
            raise ValueError(f'{folder}: final texture dimensions disagree with the benchmark')
        dimensions = tuple(settings['panel'])
        if len(dimensions) != 2 or not all(isinstance(x, int) and x > 0 for x in dimensions):
            raise ValueError(f'{folder}: missing physical screen dimensions')
    return report, dimensions


def compare(folders):
    if len({p.resolve() for p in folders}) != len(folders):
        raise ValueError('Duplicate results directory')
    groups = {name: [] for name in SCALES}
    common = panel = None
    for folder in folders:
        run, dimensions = read_run(folder)
        signature = {name: run[name] for name in (*COMMON, 'gpu')}
        signature['physical'] = run.get('physical', False)
        if common is None:
            common, panel = signature, dimensions
        if common != signature or panel != dimensions:
            raise ValueError('Different host, Flutter, guest, GPU or simulator builds')
        scale = run['scale']
        expected = 'x'.join(str((n * SCALES[scale] + 50) // 100) for n in panel)
        if run['resolution'] != expected:
            raise ValueError(f'{folder}: expected {expected} for {scale} on a landscape iPad')
        groups[scale].append(run)
    if not all(groups.values()) or len({len(runs) for runs in groups.values()}) != 1:
        raise ValueError('Supply equally many native, 80% and 50% results')
    if len({run['app_d3dim700_sha256'] for run in groups['native']}) != 1:
        raise ValueError('Native Direct3D library changed between repeats')
    summary = {}
    for scale, runs in groups.items():
        marks = [run['marks'] for run in runs]
        summary[scale] = dict(resolution=runs[0]['resolution'], marks=marks,
                              median=statistics.median(marks),
                              elapsed_s=[run['elapsed_s'] for run in runs],
                              app_d3dim700_sha256=runs[0]['app_d3dim700_sha256'])
    return dict(common=common, measurements=summary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directories', nargs='+', type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(compare(args.directories), indent=2))
    except (OSError, KeyError, TypeError, ValueError, struct.error) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
