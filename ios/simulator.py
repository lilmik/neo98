#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Restore, run and verify Neo98 on a dedicated iPad simulator."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

from verify_mark import result

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build/ios'
APP = BUILD / 'DerivedData/Build/Products/Debug-iphonesimulator/Neo98.app'
BUNDLE = 'org.neo98.Neo98Mobile'
MARK = 'Program Files/MadOnion.com/3DMark2000'
PROGRAM = '3DMark2000.exe'


def sim(*args, env=None):
    return subprocess.check_output(['xcrun', 'simctl', *args], text=True, env=env).strip()


def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def copy_new(source, target):
    if target.exists():
        if sha(source) != sha(target):
            raise ValueError(f'Different file already exists at {target.name}')
    else:
        shutil.copyfile(source, target)


def device(udid):
    devices = json.loads(sim('list', 'devices', '-j'))['devices']
    for runtime, values in devices.items():
        for entry in values:
            if entry['udid'] != udid:
                continue
            if (entry['state'] != 'Booted' or 'iPad' not in entry['deviceTypeIdentifier']
                    or not entry['name'].startswith(('Neo98 QA ', 'Neo98 3DMark '))):
                raise ValueError('Use a booted, dedicated Neo98 QA or Neo98 3DMark iPad')
            return dict(name=entry['name'], runtime=runtime, model=entry['deviceTypeIdentifier'])
    raise ValueError('Unknown simulator UDID')


def container(udid):
    return Path(sim('get_app_container', udid, BUNDLE, 'data'))


def systems(root):
    return list((root / 'Library/Application Support/Systems').glob('*/Machine.json'))


def drive(root):
    found = systems(root)
    if len(found) != 1:
        raise ValueError('Use one imported test system per simulator')
    return found[0].parent / 'C'


def stage_mark(folder, mark, dx):
    # Apply the desktop DirectX fixture only to this newly restored copy.
    # Do not ship, fetch or modify the input ZIP or the desktop data.
    if dx:
        files = json.loads((dx / '.neo98-dx9.json').read_text())['files']
        if not files or not all(Path(f).name == f and f.lower().endswith(('.dll', '.ax', '.vxd', '.exe', '.cpl', '.drv')) for f in files):
            raise ValueError('Invalid DirectX manifest')
        for filename in files:
            source = dx / 'WINDOWS/SYSTEM' / filename
            dest = folder / 'WINDOWS/SYSTEM' / filename
            if dest.exists():
                dest.chmod(0o600)
            shutil.copyfile(source, dest)
    dest = folder / MARK
    if not (mark / PROGRAM).is_file() or dest.exists():
        raise ValueError('Expected a local copy of 3DMark2000 and an unused destination')
    shutil.copytree(mark, dest)
    print(f'{PROGRAM} SHA-256 {sha(dest / PROGRAM)}')


def restore(args):
    # Only set up fresh installations. The user's normal system stays untouched.
    sim('install', args.device, args.app)
    root = container(args.device)
    if systems(root):
        raise ValueError('This test iPad already has a system')
    target = root / 'Documents/Win98SE-zh-CN.zip'
    copy_new(args.package, target)
    sim('launch', '--terminate-running-process', args.device, BUNDLE, '--test-import')
    end = time.monotonic() + 300
    while not systems(root):
        if time.monotonic() > end:
            raise ValueError('No completed system import after 300 seconds. Inspect the simulator.')
        time.sleep(1)
    folder = drive(root)
    record = json.loads((folder.parent / 'Machine.json').read_text())
    if record['language'] != 'CN' or not (folder / 'WINDOWS/EXPLORER.EXE').is_file():
        raise ValueError('Expected a simplified Chinese Windows 98 test package')
    print(f"Imported {record['title']} ({record['bytes']} bytes)", flush=True)
    if args.mark:
        stage_mark(folder, args.mark, args.dx)
    sim('launch', '--terminate-running-process', args.device, BUNDLE, '--test-start', '--test-classic')


def dos_files(root, log):
    text = log.read_text(errors='replace')
    stamp = re.findall(r'DOS fixture (d[0-9a-f]+)', text)
    if len(stamp) != 1:
        raise ValueError('Expected one DOS fixture identifier in the UI test log')
    files = {f.name.lower(): f for f in drive(root).iterdir()}
    for name, expected in {'dir': ('COMMAND.COM', 'CALC.EXE'), 'attr': ('COMMAND.COM',),
                           'ver': ('4.10.2222',), 'mem': ('65,536K', 'Conventional'),
                           'dos': ('neo98-ipad',)}.items():
        filename = stamp[0] + name + '.txt'
        if filename not in files:
            raise ValueError(f'Missing DOS output {filename}')
        data = files[filename].read_text(encoding='gbk', errors='replace')
        if not all(token in data for token in expected) or 'File not found' in data:
            raise ValueError(f'Incorrect DOS output {filename}')
        print(f'OK {filename}  {"  ".join(expected)}')
    for item in re.findall(r'Saved (N98[0-9A-F]{5}\.TXT)', text):
        if files[item.lower()].read_bytes().decode('gbk').strip() != 'Neo98 中文存盘':
            raise ValueError(f'Incorrect Notepad output {item}')
        print(f'OK {item} (GBK)')


def benchmark(args, metadata):
    if not re.fullmatch(r'[1-9][0-9]{2,3}x[1-9][0-9]{2,3}', args.resolution):
        raise ValueError('Expected WIDTHxHEIGHT, e.g. 1888x1312')
    if args.out.exists():
        raise ValueError('Use a new results directory')
    if args.install:
        sim('install', args.device, args.app)
    app = Path(sim('get_app_container', args.device, BUNDLE, 'app'))
    kernel = app / 'Frameworks/App.framework/flutter_assets/kernel_blob.bin'
    metadata.update(host_sha256=sha(app / 'Neo98'), flutter_sha256=sha(kernel),
                    flutter_engine_sha256=sha(app / 'Frameworks/Flutter.framework/Flutter'))
    root = container(args.device)
    folder = drive(root)
    game = folder / MARK
    if not (game / PROGRAM).is_file():
        raise ValueError('Install 3DMark2000 in the test drive first')
    # An optional local high-resolution runtime is private to the game.
    # Never substitute anything in WINDOWS/SYSTEM here.
    local = game / 'D3DIM700.DLL'
    if args.compat and args.scale != 'native':
        raise ValueError('Use the stock guest runtime for 80% and 50%')
    if args.scale != 'native' and local.exists():
        raise ValueError('Use a stock test copy without an application-local D3DIM700.DLL')
    if args.compat:
        copy_new(args.compat, local)
    metadata.update(executable_sha256=sha(game / PROGRAM),
                    system_d3dim700_sha256=sha(folder / 'WINDOWS/SYSTEM/D3DIM700.DLL'),
                    app_d3dim700_sha256=sha(local) if local.exists() else None,
                    scale=args.scale)
    target = args.out
    target.mkdir(parents=True, exist_ok=False)
    (target / 'settings.json').write_text(json.dumps(metadata, indent=2) + '\n')
    log = root / 'tmp/3DMark.log'
    if log.exists():
        log.rename(log.with_name(f'3DMark-prior-{time.time_ns()}.log'))
    env = dict(os.environ, SIMCTL_CHILD_NEO98_UNCAPPED='1', SIMCTL_CHILD_NEO98_METAL_STATS='1')
    env.pop('SIMCTL_CHILD_NEO98_MOBILE_TRACE', None)
    print(sim('launch', '--terminate-running-process', args.device, BUNDLE, '--test-start',
              '--test-mark', '--test-' + args.scale, env=env), flush=True)
    start = time.monotonic()
    last = None
    while True:
        data = log.read_bytes() if log.is_file() else b''
        beats = re.findall(rb'^MARK (?:desktop=|t=|render=|done |error ).*$', data, re.M)
        if beats and beats[-1] != last:
            last = beats[-1]
            print(last.decode(errors='replace'), flush=True)
            (target / '3DMark.log').write_bytes(data)
        if (b'MARK done ' in data or b'MARK error' in data or time.monotonic() - start > args.timeout or
                (time.monotonic() - start > 90 and not beats)):
            break
        time.sleep(2)
    (target / '3DMark.log').write_bytes(data)
    sim('io', args.device, 'screenshot', target / 'result.png')
    metadata.update(result(data, args.resolution))
    report = json.dumps(metadata, ensure_ascii=False, indent=2) + '\n'
    (target / 'result.json').write_text(report)
    print(report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device', required=True, help='UDID of a dedicated booted test iPad')
    parser.add_argument('--app', type=Path, default=APP)
    actions = parser.add_subparsers(dest='action', required=True)
    setup = actions.add_parser('restore', help='restore one fresh private test drive')
    setup.add_argument('package', type=Path)
    setup.add_argument('--mark', type=Path, help='local 3DMark2000 directory')
    setup.add_argument('--dx', type=Path, help='local DirectX tree with .neo98-dx9.json')
    tests = actions.add_parser('check-dos', help='verify files from a completed simulator UI test')
    tests.add_argument('log', type=Path)
    mark = actions.add_parser('benchmark')
    mark.add_argument('--scale', choices=['native', '80', '50'], required=True)
    mark.add_argument('--resolution', required=True, help='exact expected guest render size, e.g. 1888x1312')
    mark.add_argument('--compat', type=Path, help='optional local high-resolution D3DIM700.DLL')
    mark.add_argument('--install', action='store_true', help='install the current simulator app first')
    mark.add_argument('--timeout', type=int, default=2400)
    mark.add_argument('--out', type=Path, required=True, help='new results directory')
    args = parser.parse_args()
    try:
        metadata = device(args.device)
        if args.action == 'restore':
            restore(args)
        elif args.action == 'check-dos':
            dos_files(container(args.device), args.log)
        else:
            benchmark(args, metadata)
    except (KeyError, OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
