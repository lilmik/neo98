#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run or collect a developer-signed 3DMark test on an explicitly selected iPad."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import tempfile
import time
import uuid

from compare_mark import SCALES, read_run
from simulator import BUNDLE, BUILD, MARK, PROGRAM, sha
from verify_mark import result


class RunReader:
    """Read reports for one app process, over CoreDevice or a QA simulator."""

    def pull(self, source):
        raise NotImplementedError

    def status(self, run, required=('3dmark',)):
        state = json.loads(self.pull('tmp/Neo98Device.json'))
        if state['run'] != run:
            raise ValueError('Another test session is active. Refusing to mix results.')
        if state['systems'] != 1 or not state['ready'] or not set(required).issubset(state['programs']):
            raise ValueError('Expected one ready Windows test drive with ' + ', '.join(required))
        return state

    def run_states(self, run, timeout, *, can_collect=False):
        """Ignore stale startup data, then refuse to follow another process."""
        deadline = time.monotonic() + timeout
        matched = False
        reason = 'No status for this run'
        while time.monotonic() < deadline:
            try:
                state = json.loads(self.pull('tmp/Neo98Device.json'))
            except RuntimeError as exc:
                # The first launch has no status file until Flutter connects.
                reason = str(exc)
            else:
                if state.get('run') == run:
                    matched = True
                    reason = 'Last phase ' + state['phase']
                    yield state
                elif matched:
                    raise ValueError('Another test session is active. Refusing to mix results.')
            time.sleep(2)
        hint = 'Check the iPad and resume with --collect.' if can_collect else 'Check the iPad and the current run.'
        raise ValueError(reason + '. ' + hint)

    def wait_for_copy(self, run, required, timeout=90, *, machine=None):
        """Wait for this process to finish copying the drive and starting Windows."""
        for state in self.run_states(run, timeout, can_collect=True):
            if not state.get('testCopy') or (machine is None and state['systems'] != 1):
                raise ValueError('Expected one Windows system and --test-copy')
            if machine is not None and (state['systems'] < 1 or
                    ((state.get('id') or state['ready']) and state.get('id') != machine)):
                raise ValueError('Unexpected Windows system')
            if state['phase'] == 'stopped':
                raise ValueError('Windows stopped before the checks started')
            if state['ready']:
                if not set(required).issubset(state['programs']):
                    raise ValueError('Missing test programs. Expected ' + ', '.join(required))
                return state


class IPad(RunReader):
    def __init__(self, device, app, *, allow_phone=False):
        self.device = device
        self.app = app
        self.bundle = plistlib.loads((app / 'Info.plist').read_bytes())['CFBundleIdentifier']
        if self.bundle != BUNDLE:
            raise ValueError('Expected the Neo98 test app')
        data = self.command('info', 'details')
        hardware, software = data['hardwareProperties'], data['deviceProperties']
        self.phone = hardware['marketingName'].startswith('iPhone')
        supported = hardware['marketingName'].startswith('iPad') or (allow_phone and self.phone)
        if (hardware['reality'] != 'physical' or not supported
                or software['developerModeStatus'] != 'enabled'):
            raise ValueError('Select a supported paired device with Developer Mode enabled')
        self.name = hardware['marketingName']
        self.os = ('iOS ' if self.phone else 'iPadOS ') + software['osVersionNumber']
        self.domain = ['--domain-type', 'appDataContainer', '--domain-identifier', self.bundle]

    def command(self, *args, launch=None):
        cmd = ['xcrun', 'devicectl', 'device', *args, '--device', self.device, '--quiet',
               '--timeout', '30', '--json-output', '-']
        if launch:
            cmd.extend(launch)
        process = subprocess.run(cmd, capture_output=True, text=True)
        if process.returncode:
            raise RuntimeError(process.stderr.splitlines()[0] if process.stderr else 'devicectl failed')
        return json.loads(process.stdout)['result']

    def pull(self, source):
        # CoreDevice may return 7000 when a growing log changes during a
        # transfer. Retry reads only, using a clean destination each time.
        for attempt in range(3):
            with tempfile.TemporaryDirectory() as scratch:
                path = Path(scratch) / 'transfer'
                try:
                    self.command('copy', 'from', *self.domain, '--source', source, '--destination', str(path))
                except RuntimeError as exc:
                    if attempt == 2 or 'CoreDeviceError error 7000' not in str(exc):
                        raise
                else:
                    return path.read_bytes()
            time.sleep(1 + attempt)

    def start(self, run, scale):
        env = dict(NEO98_UNCAPPED='1', NEO98_METAL_STATS='1', NEO98_TEST_RUN=run)
        self.command('process', 'launch', '--terminate-existing', '--environment-variables', json.dumps(env),
                     launch=[self.bundle, '--', '--test-start', '--test-mark', '--test-' + scale])

    def metadata(self, state, scale):
        from hashlib import sha256
        drive = f"Library/Application Support/Systems/{str(uuid.UUID(state['id'])).upper()}/C"
        program = f'{drive}/{MARK}'
        files = self.command('info', 'files', *self.domain, '--subdirectory', program, '--no-recurse')['files']
        names = {f['name'].upper(): f['name'] for f in files}
        local = names.get('D3DIM700.DLL')
        if local and scale != 'native':
            raise ValueError('The two reduced scales require the stock guest libraries')
        return dict(name=self.name, model=self.name, runtime=self.os, physical=True, panel=state['panel'],
                    scale=scale, host_sha256=sha(self.app / 'Neo98'),
                    flutter_sha256=sha(self.app / 'Frameworks/App.framework/App'),
                    flutter_engine_sha256=sha(self.app / 'Frameworks/Flutter.framework/Flutter'),
                    executable_sha256=sha256(self.pull(f'{program}/{PROGRAM}')).hexdigest(),
                    system_d3dim700_sha256=sha256(self.pull(f'{drive}/WINDOWS/SYSTEM/D3DIM700.DLL')).hexdigest(),
                    app_d3dim700_sha256=sha256(self.pull(f'{program}/{local}')).hexdigest() if local else None)


def measure(args):
    target = args.out
    if (target / 'result.json').exists():
        raise ValueError('This directory already contains a completed measurement')
    if not args.collect and target.exists():
        raise ValueError('Provide a new directory when starting a test')
    ipad = IPad(args.device, args.app)
    target.mkdir(exist_ok=True, parents=True)
    run = args.collect or str(uuid.uuid4()).upper()
    marker = target / 'run.txt'
    if marker.exists() and marker.read_text().strip() != run:
        raise ValueError('Different session in this directory')
    marker.write_text(run + '\n')
    if not args.collect:
        print('Starting a fresh test on', ipad.name, run, flush=True)
        ipad.start(run, args.scale)
        time.sleep(12)
    state = ipad.status(run)
    meta = ipad.metadata(state, args.scale)
    resolution = 'x'.join(str((n * SCALES[args.scale] + 50) // 100) for n in state['panel'])
    if state['frame'] != list(map(int, resolution.split('x'))):
        raise ValueError('The active guest resolution does not match this scale')
    settings = target / 'settings.json'
    if settings.exists() and json.loads(settings.read_text()) != meta:
        raise ValueError('The application, scale or test drive changed before collection resumed')
    settings.write_text(json.dumps(meta, indent=2) + '\n')
    deadline = time.monotonic() + args.timeout
    while True:
        data = ipad.pull('tmp/3DMark.log')
        (target / '3DMark.log').write_bytes(data)
        lines = re.findall(rb'^MARK (?:t=|render|done|error).*$', data, re.M)
        if lines:
            print(lines[-1].decode(errors='replace'), flush=True)
        if b'MARK done ' in data or b'MARK error' in data:
            break
        if time.monotonic() > deadline:
            raise ValueError('Time limit reached. Use --collect with the same run ID to reconnect.')
        time.sleep(25)
    measured = result(data, resolution)
    # Do not collect iPad system screenshots or any unrelated user data.
    time.sleep(2)
    if ipad.status(run)['phase'] != 'benchmark-ended':
        raise ValueError('The app has not reported a completed run')
    (target / 'result.png').write_bytes(ipad.pull(f'tmp/{run}.png'))
    report = dict(meta, **measured)
    (target / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    read_run(target)
    print(resolution, 'score', report['marks'], 'GPU', report['gpu'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True, help='paired physical test iPad UDID')
    parser.add_argument('--app', type=Path, default=BUILD / 'PhysicalBuild/Build/Products/Release-iphoneos/Neo98.app')
    parser.add_argument('--scale', choices=list(SCALES), required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--timeout', type=int, default=2700)
    parser.add_argument('--collect', help='resume collection from the active test UUID, without relaunching')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        if args.collect:
            args.collect = str(uuid.UUID(args.collect)).upper()
        measure(args)
    except (KeyError, RuntimeError, ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
