#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline Neo98 system packages. A ZIP contains one C/, optional D/ and
C.registry, and a versioned manifest. Checksums detect accidental
damage, not the authenticity of programs. Only import trusted systems.
"""
import errno
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import tempfile
import unicodedata
import zipfile

import win98_c
import win98_source

MANIFEST = 'Neo98.json'
FORMAT = 'neo98-system'
VERSION = 1
MAX_MANIFEST = 64 << 20
CHUNK = 1 << 20
PACKAGE_D = '.neo98-package-d'


def package_drive_d(drive):
    # Only a disk restored with this system belongs in its backup. Never
    # infer ownership from a neighbouring directory or a global host mount.
    marker = drive.parent / PACKAGE_D
    if drive.name != 'C' or marker.is_symlink() or not marker.is_file():
        return None
    disk = drive.parent / 'D'
    if disk.is_symlink() or not disk.is_dir():
        raise RuntimeError('Missing or invalid packaged drive D:.')
    return disk

# HoldsWindows in tools/host_setup.mm looks for the same files.
REQUIRED = ('WINDOWS/EXPLORER.EXE', 'WINDOWS/SYSTEM.DAT', 'WINDOWS/USER.DAT', 'WINDOWS/FONTS/VGAFIX.FON')


def validate(root):
    root = Path(root)
    missing = [name for name in REQUIRED if not (root / name).is_file()]
    if missing:
        raise RuntimeError('Windows 98 files missing: ' + ', '.join(missing))
    return root


def check_path(name):
    if (not name or '\\' in name or ':' in name or any(ord(c) < 32 for c in name) or
            any(part in ('', '.', '..') for part in name.removesuffix('/').split('/'))):
        raise RuntimeError('The ZIP contains an unsafe path.')


def check_archive(archive, destination):
    # Do this before writing anything, including for legacy PC ZIP imports.
    names = set()
    needed = 0
    for item in archive.infolist():
        check_path(item.orig_filename)
        kind = stat.S_IFMT(item.external_attr >> 16)
        if kind and kind != (stat.S_IFDIR if item.is_dir() else stat.S_IFREG):
            raise RuntimeError('The ZIP contains a link or a special file.')
        key = unicodedata.normalize('NFC', item.filename.rstrip('/')).casefold()
        if key in names:
            raise RuntimeError('The ZIP contains duplicate paths.')
        names.add(key)
        if item.flag_bits & 1 or item.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            raise RuntimeError('Use an unencrypted ZIP with standard compression.')
        needed += item.file_size
    if needed > shutil.disk_usage(destination).free:
        raise RuntimeError('Not enough disk space to import Windows 98.')


def transfer(source, target):
    digest = hashlib.sha256()
    for block in iter(lambda: source.read(CHUNK), b''):
        digest.update(block)
        target.write(block)
    return digest.hexdigest()


def contents(drive):
    # Do not follow links to drives or personal folders outside this machine.
    def visit(path, name):
        check_path(name)
        info = path.lstat()
        if stat.S_ISDIR(info.st_mode):
            yield path, name + '/', info
            for child in sorted(path.iterdir()):
                if path == drive and child.name == win98_c.PRISTINE_MANIFEST:
                    continue
                yield from visit(child, name + '/' + child.name)
        elif stat.S_ISREG(info.st_mode):
            yield path, name, info
        else:
            raise RuntimeError(f'Cannot export a link or special file: {name}')

    yield from visit(drive, 'C')
    disk = package_drive_d(drive)
    if disk:
        yield from visit(disk, 'D')
    journal = win98_c.journal(drive)
    if os.path.lexists(journal):
        if not stat.S_ISREG(journal.lstat().st_mode):
            raise RuntimeError('Invalid registry journal.')
        yield from visit(journal, 'C.registry')


def write_package(drive, stream):
    entries = {}
    names = set()
    with zipfile.ZipFile(stream, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=2,
                         strict_timestamps=False) as archive:
        for path, name, info in contents(drive):
            key = unicodedata.normalize('NFC', name.rstrip('/')).casefold()
            if key in names:
                raise RuntimeError(f'Conflicting Windows names: {name}')
            names.add(key)
            if len(names) >= win98_source.MAX_SYSTEM_ENTRIES:  # Leave space for the manifest.
                raise RuntimeError('Too many files for a Neo98 system package.')
            entry = entries[name] = {'mtime_ns': info.st_mtime_ns}
            if name.endswith('/'):
                archive.write(path, name)
            else:
                item = zipfile.ZipInfo.from_file(path, name, strict_timestamps=False)
                item.compress_type = zipfile.ZIP_DEFLATED
                with path.open('rb') as source, archive.open(item, 'w') as target:
                    entry['sha256'] = transfer(source, target)
                entry['readonly'] = not bool(info.st_mode & 0o222)
                if info.st_size != item.file_size or info.st_mtime_ns != path.stat().st_mtime_ns:
                    raise RuntimeError(f'File changed during export: {name}')
            if len(entries) % 500 == 0:
                print(f'setup: {len(entries)} entries exported', flush=True)
        marker = win98_c.record(drive)
        if not isinstance(marker, dict) or not isinstance(marker.get('iso', {}), dict):
            raise RuntimeError('Invalid Neo98 installation metadata.')
        if marker.get('registry_journal') and 'C.registry' not in entries:
            raise RuntimeError('Missing registry journal. Restore the journal before exporting.')
        data = json.dumps({'format': FORMAT, 'version': VERSION,
                           'language': marker.get('iso', {}).get('language'),
                           'entries': entries}, ensure_ascii=False, separators=(',', ':')).encode()
        if len(data) > MAX_MANIFEST:
            raise RuntimeError('Too many files for a Neo98 system package.')
        archive.writestr(MANIFEST, data)


def export_machine(drive, output):
    drive, output = Path(drive).resolve(), Path(output).absolute()
    validate(drive)
    if not win98_c.ready(drive) or not win98_c.legacy_read(drive / win98_c.SIDECAR).is_file():
        raise RuntimeError('Choose an installed Neo98 drive C:.')
    if output.resolve().is_relative_to(drive):
        raise RuntimeError('Save the package outside drive C:.')
    disk = package_drive_d(drive)
    if disk and output.resolve().is_relative_to(disk):
        raise RuntimeError('Save the package outside drive D:.')
    if os.path.lexists(output):
        raise RuntimeError('The package already exists. Choose another name.')
    output.parent.mkdir(parents=True, exist_ok=True)
    lock = Path(str(drive) + '.host-lock')
    # Same lock as host_single.h. Never truncate the host's PID.
    with lock.open('rb' if lock.exists() else 'ab') as handle:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError('Close this Windows 98 system before exporting it.') from None
        print('setup: exporting Windows 98', flush=True)
        with tempfile.TemporaryDirectory(dir=output.parent, prefix='.neo98-export-') as scratch, \
                (Path(scratch) / 'package.zip').open('x+b') as temp:
            os.fchmod(temp.fileno(), 0o600)
            write_package(drive, temp)
            temp.flush()
            win98_source._zip_directory(temp, system=True)
            os.fsync(temp.fileno())
            # Publish only a finished archive, without replacing a racing writer.
            try:
                os.link(temp.name, output)
            except OSError as exc:
                if exc.errno not in (errno.ENOTSUP, errno.EPERM, errno.ENOSYS):
                    raise
                # FAT/exFAT cannot hard-link. Reserve the name exclusively.
                with output.open('xb'):
                    pass
                try:
                    os.replace(temp.name, output)
                except BaseException:
                    output.unlink(missing_ok=True)
                    raise
    print(f'setup: system package ready: {output}', flush=True)


def unpack_package(archive, destination):
    """Extract and verify the whole machine in private staging before activation."""
    info = archive.getinfo(MANIFEST)
    if info.file_size > MAX_MANIFEST:
        raise RuntimeError('The system package manifest is too large.')
    data = json.loads(archive.read(info))
    if (not isinstance(data, dict) or data.get('format') != FORMAT or data.get('version') != VERSION
            or not isinstance(data.get('entries'), dict)):
        raise RuntimeError('Unsupported Neo98 system package version.')
    entries = data['entries']
    if set(entries) != set(archive.namelist()) - {MANIFEST} or 'C/' not in entries:
        raise RuntimeError('The system package is incomplete.')
    if any(name.startswith('D/') for name in entries):
        (destination / PACKAGE_D).touch(mode=0o600, exist_ok=False)
    directories = []
    for count, (name, entry) in enumerate(entries.items(), 1):
        if (not (name.startswith(('C/', 'D/')) or name == 'C.registry') or not isinstance(entry, dict)
                or not isinstance(entry.get('mtime_ns'), int)):
            raise RuntimeError('Invalid system package entry.')
        path = destination / name
        stamp = entry['mtime_ns']
        if name.endswith('/'):
            path.mkdir(mode=0o700, parents=True, exist_ok=True)
            directories.append((path, stamp))
        else:
            path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
            with archive.open(name) as src, path.open('xb') as out:
                digest = transfer(src, out)
            if entry.get('sha256') != digest:
                raise RuntimeError(f'System package checksum mismatch: {name}')
            path.chmod(0o400 if entry.get('readonly') else 0o600)
            os.utime(path, ns=(stamp, stamp))
        if count % 500 == 0:
            print(f'setup: {count} entries verified', flush=True)
    for path, stamp in reversed(directories):
        os.utime(path, ns=(stamp, stamp))
    drive = destination / 'C'
    if not win98_c.ready(drive) or not win98_c.legacy_read(drive / win98_c.SIDECAR).is_file():
        raise RuntimeError('The system package has no Neo98 installation.')
    marker = win98_c.record(drive)
    if not isinstance(marker, dict):
        raise RuntimeError('Invalid Neo98 installation metadata.')
    if marker.get('registry_journal') and 'C.registry' not in entries:
        raise RuntimeError('The system package has no registry journal.')
