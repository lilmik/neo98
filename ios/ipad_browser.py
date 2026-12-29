#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure one RetroZilla first launch on a temporary copy on a signed test iPad."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import struct
import time
import uuid

from ipad_mark import IPad
from simulator import sha


def measure(ipad, machine, out, collect=False, local_page=False):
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
        ipad.command('process', 'launch', '--terminate-existing', '--environment-variables',
                     json.dumps(env), launch=[ipad.bundle, '--', '--test-start', '--test-50',
                     '--test-copy', '--test-inspect', flag, '--test-machine=' + machine])
        time.sleep(12)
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
    parser.add_argument('--device', required=True, help='paired physical iPad UDID')
    parser.add_argument('--machine', required=True, help='UUID from the installed Systems directory')
    parser.add_argument('--app', type=Path, required=True, help='installed test .app')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--collect', action='store_true', help='recover a report without relaunching')
    parser.add_argument('--local-page', action='store_true', help='also run offline JS, layout and scrolling')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        print(measure(IPad(args.device, args.app), args.machine, args.out, args.collect, args.local_page))
    except (OSError, KeyError, ValueError, RuntimeError) as exc:
        parser.error(str(exc))
