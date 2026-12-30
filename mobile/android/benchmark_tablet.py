#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""One paired run on a USB tablet with the isolated physical trial APK installed."""
from __future__ import annotations

import argparse
import base64
import contextlib
import io
import json
import os
from pathlib import Path
import re
import shlex
import stat
import struct
import subprocess
import tarfile
import time
import uuid
import zipfile

import benchmark as bench
import benchmark_graphics as gfx

PACKAGE = 'org.neo98.mobile.trial'
ACTIVITY = PACKAGE + '/org.neo98.mobile.MainActivity'
HERE = Path(__file__).resolve().parent
SCENES = ('layers', 'grid', 'palette', 'rgb555', 'demo', 'still', 'browser')
FIXTURES = ('grid', 'layers', 'palette', 'rgb555')


def seed_entries(archive):
    """Read only C and its journal. Do not transfer the games volume or host metadata."""
    seen = set()
    for info in archive.infolist():
        name = info.filename
        if not (name == 'C.registry' or name.startswith('C/')):
            continue
        path = name.removesuffix('/')
        if (set(path.split('/')) & {'', '..', '.'} or '\\' in path or path in seen
                or stat.S_ISLNK(info.external_attr >> 16)):
            raise ValueError('Unexpected entry in the system archive')
        seen.add(path)
        yield info
    if not {'C.registry', 'C/.neo98-setup.json', 'C/WINDOWS/EXPLORER.EXE'} <= seen:
        raise ValueError('Expected a complete Win98 C drive and journal')


def send_seed(archive, stream, sid, data):
    entries = list(seed_entries(archive))
    machine = dict(id=sid, title='Neo98 Test', language='zh-CN',
                   bytes=sum(i.file_size for i in entries), created=time.time() - 978307200)
    setup = json.loads(archive.read('C/.neo98-setup.json'))
    setup['registry_journal'] = f'{data}/cache/Neo98-Tablet-Trial/{sid}/C.registry'
    with tarfile.open(mode='w|', fileobj=stream, format=tarfile.GNU_FORMAT, bufsize=256*1024) as output:
        def metadata(name, values):
            value = json.dumps(values).encode()
            item = tarfile.TarInfo(name)
            item.size = len(value)
            output.addfile(item, io.BytesIO(value))

        for info in entries:
            if info.filename == 'C/.neo98-setup.json':
                metadata(info.filename, setup)
                continue
            item = tarfile.TarInfo(info.filename)
            if info.is_dir():
                item.type, item.mode = tarfile.DIRTYPE, 0o700
                output.addfile(item)
            else:
                item.size = info.file_size
                with archive.open(info) as src:
                    output.addfile(item, src)
        metadata('Machine.json', machine)


class Device:
    def __init__(self):
        serial = os.environ['ANDROID_SERIAL']
        if not serial or serial.startswith('emulator-'):
            raise ValueError('Select the physical test tablet with ANDROID_SERIAL')
        self.adb = ['adb', '-s', serial]
        self.data = self.run('shell', 'run-as', PACKAGE, 'pwd')
        if (self.data != '/data/user/0/' + PACKAGE
                or self.run('shell', 'getprop', 'ro.kernel.qemu') == '1'
                or self.run('shell', 'getprop', 'ro.product.cpu.abi') != 'arm64-v8a'
                or self.run('shell', 'wm', 'size') != 'Physical size: 1680x2520'
                or self.run('shell', 'wm', 'density') != 'Physical density: 420'):
            raise ValueError('Unexpected package or tablet, check screenshot geometry')

    def run(self, *args, script=None, timeout=90):
        return subprocess.run([*self.adb, *args], input=script, check=True, text=True,
                              stdout=subprocess.PIPE, timeout=timeout).stdout.strip()

    def private(self, script):
        return self.run('shell', '-T', 'run-as', PACKAGE, 'sh', '-s',
                        script=bench.SCRATCH + script, timeout=240)

    def seed(self, path):
        sid = str(uuid.uuid4())
        folder = 'files/Systems/' + sid
        with zipfile.ZipFile(path) as archive:
            list(seed_entries(archive))
            self.run('shell', '-T', 'run-as', PACKAGE, 'sh', '-s',
                     script=f'set -eu\ntest ! -e files/Systems\nmkdir -p {folder}\n')
            with subprocess.Popen([*self.adb, 'shell', '-T', 'run-as', PACKAGE,
                                   'tar', '-C', folder, '-xf', '-'], stdin=subprocess.PIPE) as proc:
                with proc.stdin:
                    send_seed(archive, proc.stdin, sid, self.data)
                if proc.wait(timeout=60):
                    raise RuntimeError('Trial system transfer failed')
        self.private('test -s "$1/Machine.json"\ntest -s "$1/C/.neo98-setup.json"\n')
        print('Trial C drive ready', flush=True)

    def front(self):
        lines = self.run('shell', 'dumpsys activity activities | grep topResumedActivity || true')
        return any(ACTIVITY in line or PACKAGE + '/.MainActivity' in line for line in lines.splitlines())

    @contextlib.contextmanager
    def landscape(self):
        rotation = self.run('shell', 'wm', 'user-rotation')
        old = self.run('shell', 'settings', 'get', 'system', 'user_rotation')
        if not re.fullmatch('free|lock [0-3]', rotation) or old not in ('0', '1', '2', '3'):
            raise ValueError('Unknown rotation state')
        try:
            self.run('shell', 'wm', 'user-rotation', 'lock', '1')
            yield
        finally:
            self.run('shell', 'wm', 'user-rotation', 'lock', old)
            if rotation == 'free':
                self.run('shell', 'wm', 'user-rotation', 'free')

    @contextlib.contextmanager
    def monitor(self, folder):
        tmp = self.run('shell', 'mktemp', '-d', '/data/local/tmp/neo98-power.XXXXXXXX')
        if not re.fullmatch(r'/data/local/tmp/neo98-power\.[A-Za-z0-9]+', tmp):
            raise ValueError('Unexpected monitoring path')
        script = tmp + '/tablet_energy.sh'
        self.run('push', str(HERE / 'tests/tablet_energy.sh'), script)
        with subprocess.Popen([*self.adb, 'shell', 'sh', script, tmp]) as proc:
            try:
                time.sleep(.5)
                if proc.poll() is not None:
                    raise RuntimeError('Battery sampling did not start')
                yield
            finally:
                self.run('shell', 'touch', tmp + '/stop')
                proc.wait(timeout=15)
                self.run('pull', tmp + '/energy.tsv', str(folder / 'energy.tsv'))
                self.run('shell', 'rm', script, tmp + '/stop', tmp + '/energy.tsv')
                self.run('shell', 'rmdir', tmp)

    def stop(self):
        self.run('shell', 'am', 'force-stop', PACKAGE)

    def trial(self, directory, scene, path, seconds, fixture):
        route, mode = gfx.trial_mode(scene, path, 'paced', seconds)
        if scene == 'browser':
            prepare = ('printf "%s" ' + shlex.quote(bench.offline_page()) + ' > "$dst/C/N98CPU.HTM"\n'
                       'echo "$sid" > "$dst/.ready"\n')
        else:
            prepare = 'printf "%s\\nboot-only\\n" "$sid" > "$dst/.ready"\n'
        prepare += f'printf "%s" {shlex.quote(mode)} > "$dst/.graphics"\n'
        if scene in FIXTURES:
            payload = base64.b64encode(fixture.read_bytes()).decode('ascii')
            prepare += ('test ! -e "$dst/C/N98GFX.EXE"\n'
                        f'echo {payload} | base64 -d > "$dst/C/N98GFX.EXE"\n')
        self.stop()
        self.private(bench.CLEAN + bench.COPY + prepare)
        try:
            started = int(self.run('shell', 'date', '+%s%3N'))
            self.run('shell', 'am', 'start', '-W', '-n', ACTIVITY)
            pid = self.run('shell', 'pidof', PACKAGE)
            if not pid.isdigit() or not self.front():
                raise RuntimeError('No foreground QA activity')
            tag = 'Neo98Trial' if scene == 'browser' else 'Neo98GfxTrial'
            deadline = time.monotonic() + (200 if scene == 'browser' else 105 + seconds)
            while time.monotonic() < deadline:
                time.sleep(1)
                log = self.run('logcat', '--pid=' + pid, '-d', '-v', 'epoch', '-s', tag + ':I', 'Neo98GPU:I')
                entries = [(stamp, msg) for stamp, msg in re.findall(
                    r'^\s*(\d+\.\d+).*?\b(?:Neo98GfxTrial|Neo98Trial|Neo98GPU)\s*:\s*(.+)$', log, re.M)
                           if int(float(stamp)*1000) >= started]
                results = [(stamp, msg) for stamp, msg in entries if msg.startswith('{"status"')]
                if len(results) == 1:
                    stamp, msg = results[0]
                    row = json.loads(msg)
                    row.update(started_ms=started, completed_ms=round(float(stamp)*1000),
                               renderer=next((s for _, s in entries if s.startswith('Renderer ')), ''),
                               presentation_fallback='Using synchronized CPU presentation' in log)
                    (directory / 'raw.json').write_text(json.dumps(row, indent=2) + '\n')
                    gfx.verify_trial(row, scene, route, 'paced', seconds)
                    return row
                if results or self.run('shell', 'pidof ' + PACKAGE + ' || true') != pid:
                    raise RuntimeError('Ambiguous trial log or process exited')
            raise TimeoutError('Missing trial result')
        finally:
            try:
                if self.front():
                    capture = subprocess.check_output([*self.adb, 'exec-out', 'screencap', '-p'], timeout=15)
                    if self.front() and capture.startswith(b'\x89PNG\r\n\x1a\n'):
                        (directory / 'final.png').write_bytes(capture)
                        if struct.unpack_from('>II', capture, 16) != (2520, 1680):
                            raise RuntimeError('Unexpected capture geometry')
            finally:
                self.stop()
                self.private(bench.CLEAN)


def run(device, args):
    for scene in FIXTURES:
        gfx.check_fixture(args.fixture, scene)
    bench.check_build(args.apk, 'fex', graphics=True)
    bench.offline_page()
    if not args.compare.is_file():
        raise ValueError('Build the static pixel comparator first')
    args.out.mkdir(parents=True, exist_ok=False)
    with device.landscape(), device.monitor(args.out):
        for index, scene in enumerate(args.scenes):
            seconds = 5 if scene == 'still' else 12
            folder = args.out / scene
            pair = {}
            for path in gfx.order_for(scene, 'baseline', index):
                print(f'{scene} {path}', flush=True)
                directory = folder / f'01-{path}'
                directory.mkdir(parents=True)
                row = device.trial(directory, scene, path, seconds, args.fixture)
                pair[path] = row
                values = gfx.metrics(row, scene)
                print({k: round(values[k], 2) for k in ('delivery_fps', 'cpu_ms_per_delivery',
                      'p95_ms', 'timed_total_ms', 'readbacks', 'copied') if k in values}, flush=True)
            summary = gfx.summarize([pair], scene)
            if scene != 'demo':
                summary['pixel_checks'] = [gfx.compare_images(args.compare, scene, folder,
                                                              gfx.BASELINE[scene], 1)]
            (folder / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seed', type=Path, help='Seed a fresh test install from a trusted local system ZIP')
    sub = parser.add_subparsers(dest='task')
    measure = sub.add_parser('run', help='Run one paired sample per scene')
    for key in ('apk', 'fixture', 'compare', 'out'):
        measure.add_argument('--' + key, type=Path, required=True)
    measure.add_argument('--scenes', nargs='+', choices=SCENES, default=SCENES)
    args = parser.parse_args()
    if not (args.seed or args.task):
        parser.error('Choose --seed or run')
    device = Device()
    if args.seed:
        device.seed(args.seed)
    if args.task == 'run':
        run(device, args)


if __name__ == '__main__':
    main()
