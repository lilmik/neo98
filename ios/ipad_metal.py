#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the desktop Metal fixtures on an installed developer-signed test build."""
import argparse
import json
import os
from pathlib import Path
import re
import uuid

from ipad_mark import IPad, BUILD, sha

CHECKS = ('passes', 'color', 'alpha', 'mips', 'cube', 'shaders', 'packed')


def check(ipad, name, target):
    run = str(uuid.uuid4()).upper()
    env = dict(NEO98_TEST_RUN=run, NEO98_METAL_CHECK=name)
    ipad.command('process', 'launch', '--terminate-existing', '--environment-variables', json.dumps(env),
                 launch=[ipad.bundle, '--', '--test-start'])
    for state in ipad.run_states(run, timeout=120):
        if state['phase'] != 'stopped':
            continue
        log = ipad.pull(f'tmp/{run}.metal.log')
        (target / (name + '.log')).write_bytes(log)
        results = re.findall(rb'^CHECK result=(\d+)$', log, re.M)
        if results == [b'0']:
            return 'pass'
        if results == [b'77'] and name == 'cube' and b' dxt=0 ' in log:
            return 'unsupported'
        return 'fail'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True)
    parser.add_argument('--app', type=Path, default=BUILD / 'DriverBuild/Build/Products/Release-iphoneos/Neo98.app')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--checks', nargs='+', choices=CHECKS, default=CHECKS)
    args = parser.parse_args()
    os.umask(0o077)
    ipad = IPad(args.device, args.app)
    args.out.mkdir(parents=True, exist_ok=False)
    results = {}
    report = dict(model=ipad.name, runtime=ipad.os, host_sha256=sha(args.app / 'Neo98'), checks=results)
    for name in args.checks:
        results[name] = check(ipad, name, args.out)
        print(name, results[name], flush=True)
        (args.out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n')
    if 'fail' in results.values():
        raise SystemExit(1)


if __name__ == '__main__':
    main()
