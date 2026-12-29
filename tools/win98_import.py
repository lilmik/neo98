#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Make a machine of Neo98 out of a Windows folder of a real PC, or a ZIP of one.

    python3 tools/win98_import.py FOLDER/C --export BACKUP.zip
    python3 tools/win98_import.py SOURCE --target FOLDER/C

The source is only read: the machine is a copy (on APFS a clone, which takes no
space until something changes), with the settings an ISO install gets as well.
The setup assistant of the Mac app runs this file; tools/linux_setup.py uses it
for its imports. docs/FIRST-START.md, "A Windows folder with updated system
files".
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import time
import zipfile
import win98_c
import win98_package
import win98_source
from win98_package import REQUIRED, validate


def spelled(root, name):
    """The file of a Windows path in a folder where case counts, or None."""
    path = Path(root)
    for part in name.split('/'):
        if not (path / part).exists():
            part = next((p.name for p in (path.iterdir() if path.is_dir() else ())
                         if p.name.upper() == part.upper()), None)
            if part is None: return None
        path /= part
    return path


def capitals(root):
    """Give the files Neo98 opens by name their spelling: a copy off a PC may say Windows/Explorer.exe."""
    for name in REQUIRED:
        parts = name.split('/')
        for depth in range(1, len(parts) + 1):
            wanted = Path(root, *parts[:depth])
            found = spelled(root, '/'.join(parts[:depth]))
            if found and found != wanted: found.rename(wanted)


def unlock(root):
    """Give the read-only files of a PC back to Windows.

    macOS shows the read-only attribute of a FAT disk as the flag of a locked
    file, and a copy keeps it. Nobody can write, rename or delete such a file,
    so Windows could not either after taking the attribute away. The host knows
    a read-only file by its mode (tools/host_volume.h); a folder with a sidecar
    has the attributes there already."""
    def free(path, readonly):
        info = os.lstat(path)
        if not info.st_flags & stat.UF_IMMUTABLE: return
        os.chflags(path, info.st_flags & ~stat.UF_IMMUTABLE, follow_symlinks=False)
        if readonly and stat.S_ISREG(info.st_mode): os.chmod(path, stat.S_IMODE(info.st_mode) & ~0o222)

    free(root, False)
    for directory, folders, files in os.walk(root):
        known = win98_c.legacy_read(Path(directory) / win98_c.SIDECAR).is_file()
        for name in folders + files:
            free(os.path.join(directory, name), not known)


def copy_folder(source, target):
    """Copy the drive with its times. On a Mac `cp -c` clones each file where
    the volume can and copies it elsewhere: seconds instead of minutes."""
    if sys.platform != 'darwin':
        shutil.copytree(source, target)
        return
    result = subprocess.run(['/bin/cp', '-cRp', str(source), str(target)], capture_output=True, text=True,
                            errors='replace')
    if result.returncode:
        lines = result.stderr.strip().splitlines()
        raise RuntimeError('Could not copy the Windows 98 folder: ' + (lines[-1] if lines else 'cp failed'))
    unlock(target)


def import_machine(source, target):
    source, target = Path(source).resolve(), Path(target).absolute()
    if os.path.lexists(target) or os.path.lexists(win98_c.journal(target)):
        raise RuntimeError(f'Destination folder already exists: {target}')
    if source.is_dir():
        # Before anything is made: the destination could lie in the source.
        missing = [name for name in REQUIRED if not spelled(source, name)]
        if missing: raise RuntimeError('Windows 98 files missing: ' + ', '.join(missing))
        if target.resolve().is_relative_to(source):
            raise RuntimeError('The destination must not be inside the source folder.')
    # A new system folder can be published in one rename, journal included.
    # Also support legacy callers adding a drive to an existing directory.
    new_system = target.name == 'C' and not os.path.lexists(target.parent)
    base = target.parent.parent if new_system else target.parent
    base.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.neo98-import-', dir=base) as work:
        temporary = Path(work) / 'machine'
        temporary.mkdir(mode=0o700)
        staging = temporary / 'C'
        if source.is_dir():
            print('setup: copying Windows 98', flush=True)
            copy_folder(source, staging)
            journal = win98_c.journal(source)
            if journal.is_file(): shutil.copy2(journal, temporary / 'C.registry')
        else:
            print('setup: checking and extracting the ZIP', flush=True)
            extracted = Path(work) / 'zip'
            with win98_source.open_zip(source, system=True) as archive:
                win98_package.check_archive(archive, temporary)
                if win98_package.MANIFEST in archive.namelist():
                    win98_package.unpack_package(archive, temporary)
                else:
                    archive.extractall(extracted)
            if extracted.exists():
                candidates = [p.parent for p in extracted.rglob('*')
                              if p.name.upper() == 'WINDOWS' and p.is_dir() and spelled(p, 'EXPLORER.EXE')]
                if len(candidates) != 1:
                    raise RuntimeError('The ZIP must contain exactly one Windows 98 drive C:.')
                shutil.move(str(candidates[0]), staging)
                journal = win98_c.journal(candidates[0])
                if journal.is_file(): shutil.copy2(journal, temporary / 'C.registry')
        capitals(staging)
        validate(staging)
        # An imported original gets the same host settings as an ISO install.
        # An existing NEO98 machine retains its journal and configuration.
        if not win98_c.ready(staging):
            import win98_folder
            import win98_time_zone
            import win98_glide_driver
            import win98_short_names
            print('setup: preparing Windows 98', flush=True)
            journal = temporary / 'C.registry'
            win98_folder.cleanup(staging, staging, journal)
            try:
                win98_time_zone.apply(staging, journal)
            except SystemExit as error:
                # A PC whose registry lacks the zone keeps the one it has.
                print(f'setup: time zone unchanged: {error}', flush=True)
            win98_glide_driver.apply(staging, journal)
            # Registry, shortcuts and settings of the PC name files by 8.3
            # names a copy has lost.
            count = win98_short_names.apply(staging, source)
            print(f'setup: {count} short file names of the PC found', flush=True)
            # The host opens a drive by the sidecar of its root; a folder copied
            # off a PC has none. The host fills it, and those of the folders
            # below, with the 8.3 names it gives when it first lists them.
            index = staging / win98_c.SIDECAR
            if not index.exists(): index.write_text(win98_folder.SIDECAR_HEADER, encoding='latin-1')
            print('setup: recording checksums', flush=True)
            count = win98_c.write_checksums(staging)
            (staging / win98_c.MARKER).write_text(json.dumps({'imported': True, 'checksums': count,
                'created': time.strftime('%Y-%m-%dT%H:%M:%S')}, indent=2) + '\n')
        (staging / win98_c.PRISTINE_MANIFEST).unlink(missing_ok=True)
        journal = temporary / 'C.registry'
        if journal.is_file():
            marker = win98_c.legacy_read(staging / win98_c.MARKER)
            record = json.loads(marker.read_text())
            if isinstance(record, dict) and 'registry_journal' in record:
                record['registry_journal'] = str(win98_c.journal(target))
                marker.write_text(json.dumps(record, indent=2) + '\n')
        disk = temporary / 'D'
        marker_d = temporary / win98_package.PACKAGE_D
        if disk.is_dir() and target.name != 'C':
            raise RuntimeError('Choose a machine folder with C and D for this package.')
        if new_system:
            if os.path.lexists(target.parent):
                raise RuntimeError(f'Destination already exists: {target.parent}')
            os.rename(temporary, target.parent)
        else:
            if os.path.lexists(target) or os.path.lexists(win98_c.journal(target)):
                raise RuntimeError(f'Destination already exists: {target}')
            have_journal = journal.is_file()
            moved_disk = False
            moved_marker = False
            try:
                if disk.is_dir():
                    if os.path.lexists(target.parent / 'D') or os.path.lexists(target.parent / marker_d.name):
                        raise RuntimeError('Destination already has a drive D:.')
                    os.rename(disk, target.parent / 'D')
                    moved_disk = True
                    os.rename(marker_d, target.parent / marker_d.name)
                    moved_marker = True
                if have_journal: os.rename(journal, win98_c.journal(target))
                os.rename(staging, target)
            except BaseException:
                if moved_marker and staging.exists():
                    os.rename(target.parent / marker_d.name, marker_d)
                if moved_disk and staging.exists():
                    os.rename(target.parent / 'D', disk)
                if have_journal and staging.exists() and not journal.exists() and win98_c.journal(target).is_file():
                    os.rename(win98_c.journal(target), journal)
                raise
    print(f'setup: Windows 98 ready in {target}', flush=True)


def stop_on_terminate():
    """Cancel sends SIGTERM. As an exception it takes the unfinished copy with
    it; the signal's own way out would leave gigabytes behind."""
    def stop(signum, frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, stop)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('source', type=Path)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--target', type=Path, help='drive C: of the new machine')
    mode.add_argument('--export', type=Path, help='save the source drive C: as a new system ZIP')
    args = parser.parse_args(argv)
    stop_on_terminate()
    try:
        if args.export:
            win98_package.export_machine(args.source, args.export)
        else:
            import_machine(args.source, args.target)
        return 0
    except KeyboardInterrupt:
        print('setup: cancelled', flush=True)
        return 2
    except (RuntimeError, OSError, ValueError, OverflowError, zipfile.BadZipFile) as error:
        print(f'setup: ERROR: {error}', flush=True)
        return 1


if __name__ == '__main__':
    sys.exit(main())
