#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Make a private runtime on this host. No Windows files, settings or keys are copied.

This is not a redistributable AppImage. It uses this installation's desktop
libraries and drivers. The menu can keep pointing at current across upgrades.
"""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / 'tools'
sys.path[:0] = [str(TOOLS), str(ROOT)]
os.environ.setdefault('NEO98_LLVM_BIN', str(ROOT / 'build/local/usr/lib/llvm-19/bin'))
from linux_app import SETUP_FILES
from build_host_devices import FILES as DEVICE_FILES
import setup_win98
import state_layout

KIT = ROOT / 'build/local/usr'
LIB = Path('lib/aarch64-linux-gnu')


def copy(source, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, dest)


def materialize(dest, binary):
    layout = binary.with_name(binary.name + '.layout')
    identity = state_layout.build_identity(binary)
    header = layout.read_bytes()[:48]
    if (len(identity) != 16 or not any(identity) or header[:8] != b'A98LAY04'
            or header[28:44] != identity or layout.stat().st_size <= 48):
        raise ValueError('Build the host and matching state layout first')
    build = dest / 'build'
    copy(binary, build / 'neo98-host')
    copy(layout, build / 'neo98-host.layout')
    saved = build / '.state-layouts' / (identity.hex() + '.layout')
    saved.parent.mkdir()
    os.link(build / 'neo98-host.layout', saved)
    for path in ('neo98-arm64', 'COPYING', 'docs/images/icon.png',
                 'build/unicorn-host/lib/libunicorn.so.2',
                 'build/dosbox-pure-host/lib/libdosbox-pure.so'):
        copy(ROOT / path, dest / path)
    for name in (*SETUP_FILES, 'inspect_local_iso.py'):
        copy(TOOLS / name, dest / 'tools' / name)
    # Match the upstream Linux package layout used by Service::SeedFiles.
    for name in DEVICE_FILES:
        copy(ROOT / 'build/host-devices' / name, dest / 'share/neo98' / name)
    shutil.copytree(TOOLS / 'freedos_boot', dest / 'tools/freedos_boot')
    kit = build / 'local/usr'
    files = [LIB / 'libshaderc.so.1', LIB / 'qemu/accel-tcg-i386.so', Path('bin/mtools')]
    for tool in setup_win98.TOOLS:
        if (KIT / 'bin' / tool).resolve() == KIT / 'bin/mtools':
            (kit / 'bin').mkdir(parents=True, exist_ok=True)
            (kit / 'bin' / tool).symlink_to('mtools')
        else:
            files.append(Path('bin') / tool)
    env = dict(os.environ, LD_LIBRARY_PATH=str(KIT / LIB), LC_ALL='C')
    for path in files:
        copy(KIT / path, kit / path)
        # ldd includes indirect dependencies. Keep the requested sonames.
        listing = subprocess.check_output(['ldd', KIT / path], env=env, text=True)
        if 'not found' in listing:
            raise ValueError(f'Unresolved dependency in {path}')
        for line in listing.splitlines():
            match = re.match(r'\s*(\S+) => (.*?) \(0x[0-9a-fA-F]+\)', line)
            if match and Path(match[2]).is_relative_to(KIT):
                copy(Path(match[2]), kit / LIB / match[1])
    for directory in ('qemu', 'seabios', 'tessdata'):
        shutil.copytree(KIT / 'share' / directory, kit / 'share' / directory, symlinks=True)
    for path in dest.rglob('*'):
        if path.is_symlink() and not path.resolve(strict=True).is_relative_to(dest):
            raise ValueError(f'Dependency points outside installed tree: {path}')
    if identity != state_layout.build_identity(build / 'neo98-host'):
        raise RuntimeError('The build changed while copying it')
    return identity.hex()


def manifest(folder):
    entries = {}
    for path in sorted(folder.rglob('*')):
        if path.is_symlink():
            value = 'link ' + os.readlink(path)
        elif path.is_file() and path != folder / 'manifest.json':
            value = hashlib.sha256(path.read_bytes()).hexdigest()
        else:
            continue
        entries[str(path.relative_to(folder))] = value
    return json.dumps(entries, indent=2, sort_keys=True) + '\n'


def probe(root, iso):
    # No source tree, compiler, active profile or desktop on the search path.
    kit = root / 'build/local/usr'
    with tempfile.TemporaryDirectory(dir=root.parent) as temp:
        env = dict(HOME=temp, PATH='/usr/bin:/bin', LANG='C.UTF-8', PYTHONNOUSERSITE='1',
                   PYTHONDONTWRITEBYTECODE='1', SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='dummy')

        def check(*cmd, stdin=b''):
            result = subprocess.run(cmd, cwd=temp, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    timeout=120, input=stdin)
            if result.returncode:
                raise RuntimeError(f'{cmd[0]} returned {result.returncode}: {result.stdout[-500:]!r}')
            return result.stdout

        check(root / 'neo98-arm64', '--help')
        if iso:
            check(root / 'neo98-arm64', '--inspect-iso', iso)
        env.update(PATH=str(kit / 'bin') + ':/usr/bin:/bin', LD_LIBRARY_PATH=str(kit / LIB),
                   QEMU_MODULE_DIR=str(kit / LIB / 'qemu'), NEO98_TOOLKIT=str(kit),
                   PYTHONPATH=str(root / 'tools'), TESSDATA_PREFIX=str(kit / 'share/tessdata'))
        check('python3', '-c', 'import linux_setup, setup_win98, win98_first_boot, ctypes; '
              'ctypes.CDLL("libshaderc.so.1"); setup_win98.use_toolkit()')
        check('qemu-system-i386', '-L', kit / 'share/qemu', '-M', 'pc', '-cpu', 'pentium2', '-accel', 'tcg',
              '-vga', 'cirrus', '-nic', 'none', '-display', 'none', '-S', '-monitor', 'stdio', stdin=b'quit\n')
        check('mcopy', '-V')
        check('cabextract', '--version')
        if b'eng' not in check('tesseract', '--list-langs'):
            raise ValueError('Missing OCR data')


def main():
    data = Path(os.environ.get('XDG_DATA_HOME') or Path.home() / '.local/share')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--prefix', type=Path, default=data / 'neo98/arm64')
    parser.add_argument('--binary', type=Path, default=ROOT / 'build/neo98-host')
    parser.add_argument('--iso', type=Path, help='Also verify the ISO inspection command')
    args = parser.parse_args()
    os.umask(0o077)
    prefix = args.prefix.resolve()
    versions = prefix / 'versions'
    versions.mkdir(parents=True, exist_ok=True)
    current = prefix / 'current'
    with (prefix / '.install.lock').open('a') as lock, tempfile.TemporaryDirectory(dir=prefix) as work:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if current.is_symlink():
            if current.resolve().parent != versions:
                raise ValueError('The current link belongs to another install')
        elif current.exists():
            raise FileExistsError(current)
        stage = Path(work) / 'runtime'
        identity = materialize(stage, args.binary.resolve(strict=True))
        text = manifest(stage)
        (stage / 'manifest.json').write_text(text)
        version = versions / (identity + '-' + hashlib.sha256(text.encode()).hexdigest()[:12])
        if version.exists():
            if version.is_symlink() or manifest(version) != text:
                raise RuntimeError('Version directory already exists with different contents')
            probe(version, args.iso.resolve(strict=True) if args.iso else None)
        else:
            probe(stage, args.iso.resolve(strict=True) if args.iso else None)
            stage.rename(version)
        link = Path(work) / 'current'
        link.symlink_to(version.relative_to(prefix))
        os.replace(link, current)
        print('Verified private runtime', version.name)
        print(current / 'neo98-arm64')


if __name__ == '__main__':
    main()
