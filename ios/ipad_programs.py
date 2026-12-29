#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise applications on a dedicated iPad test drive without a UI test runner."""
import argparse
import json
import os
from pathlib import Path
import struct
import time
import uuid

from ipad_mark import IPad
from simulator import BUILD

PROGRAMS = ('dos', 'calc', 'notepad', 'wordpad', 'paint')
FRAMES = ('version', 'dos', 'memory', 'calc', 'notepad', 'wordpad', 'paint')


def check(args):
    ipad = IPad(args.device, args.app)
    if args.collect:
        run = str(uuid.UUID((args.out / 'run.txt').read_text().strip())).upper()
    else:
        args.out.mkdir(parents=True)
        run = str(uuid.uuid4()).upper()
        (args.out / 'run.txt').write_text(run + '\n')
        ipad.command('process', 'launch', '--terminate-existing', '--environment-variables',
                     json.dumps({'NEO98_TEST_RUN': run}), launch=[ipad.bundle, '--', '--test-start',
                     '--test-classic', '--test-inspect', '--test-programs', '--test-copy'])

    ipad.wait_for_copy(run, PROGRAMS)
    deadline = time.monotonic() + 150
    while True:
        progress = json.loads(ipad.pull(f'tmp/{run}-checks.json'))
        print(progress['step'], progress['status'], flush=True)
        if progress['status'] != 'running':
            break
        if time.monotonic() >= deadline:
            raise ValueError('Timed out. Check the test iPad and resume with --collect.')
        time.sleep(3)
    state = ipad.status(run, PROGRAMS)
    if not state.get('testCopy') or state['frame'] != [800, 600]:
        raise ValueError('Expected the 800x600 test desktop on an isolated copy')
    if progress['status'] != 'passed' or progress['completed'] != list(FRAMES):
        raise ValueError(f"Program checks incomplete at {progress['step']}")
    for name in FRAMES:
        data = ipad.pull(f'tmp/{run}-{name}.png')
        if (data[:16] != b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR'
                or len(data) < 24 or struct.unpack('>II', data[16:24]) != (800, 600)):
            raise ValueError(f'Invalid frame for {name}')
        (args.out / f'{name}.png').write_bytes(data)
    summary = dict(progress, model=ipad.name, runtime=ipad.os, resolution=state['frame'])
    (args.out / 'checks.json').write_text(json.dumps(summary, indent=2) + '\n')
    print('Review the guest images in', args.out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True, help='paired physical test iPad UDID')
    parser.add_argument('--app', type=Path, default=BUILD / 'PhysicalBuild/Build/Products/Release-iphoneos/Neo98.app')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--collect', action='store_true', help='recover this last run without relaunching')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        check(args)
    except (ValueError, OSError, KeyError, RuntimeError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
