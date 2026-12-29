#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check a completed device or simulator 3DMark2000 run against the desktop criteria."""
from pathlib import Path
import argparse
import json
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from benchmark_macos_games import check_mode, mark_score  # noqa: E402


def result(data, resolution):
    if not re.fullmatch(r'[1-9][0-9]{2,3}x[1-9][0-9]{2,3}', resolution):
        raise ValueError('Expected WIDTHxHEIGHT, e.g. 1888x1312')
    if (re.findall(rb'^MARK begin (.*)$', data, re.M) != [b'custom=1 uncapped=1'] or
            b'MARK error' in data or b'3DMark Error' in data):
        raise ValueError('Expected one uncapped custom project without errors')
    desktop = re.findall(rb'^MARK desktop=(\d+x\d+) gpu=(.*)$', data, re.M)
    renders = re.findall(rb'^MARK render=(\d+x\d+) ', data, re.M)
    mode = resolution.encode()
    if len(desktop) != 1 or desktop[0][0] != mode or renders != [mode] or not desktop[0][1].startswith(b'Metal '):
        raise ValueError('Unexpected desktop, render extent or GPU')
    surfaces = re.findall(rb'^MARK t=[0-9.]+ surface=(\d+x\d+) ', data, re.M)
    modes = re.findall(rb'^MARK t=.*? mode=(\d+x\d+x\d+) ', data, re.M)
    if set(surfaces) != {mode} or len(modes) != len(surfaces) or set(modes) != {mode + b'x32'}:
        raise ValueError('Unexpected mode or surface change during run')
    # Check the real Display Window dimensions, color/texture formats,
    # double frame buffer, hardware T&L and depth set in the guest dialog.
    check_mode('mark2000', data, resolution)
    done = re.findall(rb'^MARK done t=(\d+\.\d+) passes=(\d+)$', data, re.M)
    samples = re.findall(rb'^METAL passes=.*$', data, re.M)
    if len(done) != 1 or not samples or float(done[0][0]) <= 0:
        raise ValueError('Missing completion or Metal counters')
    # Multiple downloads of a running test must not be concatenated or
    # confused with the score window from a previous launch.
    timeline = re.findall(rb'^MARK (begin|desktop|render|done)\b', data, re.M)
    if timeline != [b'begin', b'desktop', b'render', b'done']:
        raise ValueError('Unexpected benchmark event sequence')
    times = [float(t) for t in re.findall(rb'^MARK t=(\d+\.\d+) ', data, re.M)]
    if len(times) != len(surfaces) or times != sorted(times) or times[-1] > float(done[0][0]):
        raise ValueError('Invalid benchmark timestamps')
    counters = {k.decode(): int(v) for k, v in re.findall(rb'(\w+)=(\d+)', samples[-1])}
    if (counters.get('passes') != int(done[0][1]) or not counters['passes'] or
            not counters.get('batches') or not counters.get('load_clears')):
        raise ValueError('Missing or inconsistent rendering work')
    pipelines = re.findall(rb'^METAL pipeline key=.*$', data, re.M)
    stats = [{k.decode(): int(v) for k, v in re.findall(
        rb'\b(ready|wait_us|success)=(\d+)', line)} for line in pipelines]
    if not stats or any(p.get('success') != 1 or p.get('ready') not in (0, 1) or 'wait_us' not in p for p in stats):
        raise ValueError('Missing or failed Metal pipeline compilation')
    # The only score is the numeric label next to "3D marks" in the real
    # overall-score dialog. Do not infer it from timing or render counters.
    score = mark_score(data)
    if score <= 0:
        raise ValueError('Expected a positive overall score')
    return dict(resolution=resolution, marks=score, gpu=desktop[0][1].decode(),
                elapsed_s=float(done[0][0]), metal=counters, pipelines=stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('resolution')
    args = parser.parse_args()
    try:
        print(json.dumps(result(args.log.read_bytes(), args.resolution), indent=2))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
