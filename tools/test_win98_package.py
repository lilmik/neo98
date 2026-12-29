#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Round trip and failure cases using synthetic system files only."""
import contextlib
import errno
import fcntl
import io
import json
import os
from pathlib import Path
import stat
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import win98_c
import win98_import
import win98_package as package


class SystemPackage(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        quiet = contextlib.redirect_stdout(io.StringIO())
        quiet.__enter__()
        self.addCleanup(quiet.__exit__, None, None, None)
        self.root = Path(root.name)
        self.drive = self.root / '簡體測試' / 'drive-c'
        self.target = self.root / 'restored' / 'C'
        self.archive = self.root / '備份.zip'
        self.journal = win98_c.journal(self.drive)
        for name in (*win98_import.REQUIRED, 'WINDOWS/SYSTEM/KERNEL32.DLL', '中文目錄/測試.txt'):
            path = self.drive / name
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_bytes(name.encode())
        self.journal.write_bytes(b'NEO98REG1-test')
        (self.drive / win98_c.SIDECAR).write_bytes('測試'.encode('cp950'))
        (self.drive / '.neo98-ansi').write_bytes(b'950\n')
        (self.drive / win98_c.MARKER).write_text(json.dumps({
            'iso': {'language': 'TW'}, 'registry_journal': str(self.journal)}))
        (self.drive / 'empty').mkdir()
        self.readonly = self.drive / 'WINDOWS/EXPLORER.EXE'
        self.readonly.chmod(0o400)
        os.utime(self.readonly, (12345, 12345))

    def export(self):
        package.export_machine(self.drive, self.archive)

    def test_round_trip(self):
        self.export()
        self.assertEqual(stat.S_IMODE(self.archive.stat().st_mode), 0o600)
        with zipfile.ZipFile(self.archive) as archive:
            self.assertEqual(json.loads(archive.read(package.MANIFEST))['language'], 'TW')
            self.assertNotIn('C.host-lock', archive.namelist())
        win98_import.import_machine(self.archive, self.target)
        self.assertEqual(win98_c.ansi_codec(self.target), 'cp950')
        self.assertEqual(win98_c.journal(self.target).read_bytes(), self.journal.read_bytes())
        self.assertEqual(win98_c.record(self.target)['registry_journal'], str(win98_c.journal(self.target)))
        self.assertEqual(win98_c.record(self.drive)['registry_journal'], str(self.journal))
        for src in self.drive.rglob('*'):
            dst = self.target / src.relative_to(self.drive)
            if src.is_dir():
                self.assertTrue(dst.is_dir())
            elif src.name != win98_c.MARKER:
                self.assertEqual(src.read_bytes(), dst.read_bytes())
                self.assertEqual(src.stat().st_mtime_ns, dst.stat().st_mtime_ns)
                self.assertEqual(bool(src.stat().st_mode & 0o222), bool(dst.stat().st_mode & 0o222))

    def test_failures_leave_no_drive_or_journal(self):
        self.export()
        for case in ('changed', 'missing', 'version', 'invalid'):
            with self.subTest(case=case):
                bad = self.root / 'broken.zip'
                with zipfile.ZipFile(self.archive) as src, zipfile.ZipFile(bad, 'w') as out:
                    for name in src.namelist():
                        if case == 'missing' and name == 'C.registry':
                            continue
                        data = src.read(name)
                        if case == 'changed' and name == 'C.registry':
                            data += b'modified'
                        if name == package.MANIFEST:
                            if case == 'version': data = json.dumps(dict(json.loads(data), version=999))
                            if case == 'invalid': data = 'not-json'
                        out.writestr(name, data)
                with self.assertRaises((RuntimeError, ValueError)):
                    win98_import.import_machine(bad, self.target)
                self.assertFalse(self.target.parent.exists())

    def test_no_overwrite_or_recursion(self):
        self.export()
        saved = self.archive.read_bytes()
        with self.assertRaises(RuntimeError): self.export()
        self.assertEqual(saved, self.archive.read_bytes())
        with self.assertRaises(RuntimeError): package.export_machine(self.drive, self.drive / 'inside.zip')
        self.target.parent.mkdir()
        win98_c.journal(self.target).write_bytes(b'keep')
        with self.assertRaises(RuntimeError): win98_import.import_machine(self.archive, self.target)
        self.assertEqual(win98_c.journal(self.target).read_bytes(), b'keep')
        self.assertFalse(self.target.exists())

    def test_reject_running_system_and_symlinks(self):
        with Path(str(self.drive) + '.host-lock').open('w') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            with self.assertRaisesRegex(RuntimeError, 'Close'): self.export()
        (self.drive / 'link').symlink_to(self.journal)
        with self.assertRaisesRegex(RuntimeError, 'link'): self.export()
        self.assertFalse(self.archive.exists())

    def test_reject_unsafe_zip_entries(self):
        for name in ('../other', '/absolute', 'C/../file', 'C/./file', 'C:/file', 'C\\file', 'C/link', 'c/File'):
            with self.subTest(name=name):
                with zipfile.ZipFile(self.archive, 'w') as archive:
                    archive.writestr('C/file', b'x')
                    item = zipfile.ZipInfo(name)
                    if name == 'C/link': item.external_attr = (stat.S_IFLNK | 0o777) << 16
                    archive.writestr(item, b'outside')
                with self.assertRaisesRegex(RuntimeError, 'ZIP'):
                    win98_import.import_machine(self.archive, self.target)
                self.assertFalse(self.target.parent.exists())

    def test_rollback_and_cancel(self):
        self.export()
        self.target.parent.mkdir()
        rename = os.rename
        def fail(src, dst):
            if dst == self.target: raise KeyboardInterrupt
            return rename(src, dst)
        with patch.object(os, 'rename', side_effect=fail), self.assertRaises(KeyboardInterrupt):
            win98_import.import_machine(self.archive, self.target)
        self.assertEqual(list(self.target.parent.iterdir()), [])
        self.archive.unlink()
        with patch.object(package, 'transfer', side_effect=KeyboardInterrupt), self.assertRaises(KeyboardInterrupt):
            self.export()
        self.assertFalse(self.archive.exists())
        self.assertFalse(list(self.root.glob('.neo98-export-*')))

    def test_game_drive_round_trip(self):
        self.export()
        win98_import.import_machine(self.archive, self.target)
        base = self.target.parent
        (base / 'D').mkdir()
        (base / 'D' / 'save.dat').write_bytes(b'game')
        self.assertIsNone(package.package_drive_d(self.target))
        (base / package.PACKAGE_D).touch()
        with self.assertRaises(RuntimeError):
            package.export_machine(self.target, base / 'D/game.zip')
        game = self.root / 'game.zip'
        package.export_machine(self.target, game)
        fresh = self.root / 'fresh'
        win98_import.import_machine(game, fresh / 'C')
        self.assertEqual(package.package_drive_d(fresh / 'C'), fresh / 'D')
        self.assertEqual((fresh / 'D/save.dat').read_bytes(), b'game')
        existing = self.root / 'existing'
        (existing / 'D').mkdir(parents=True)
        with self.assertRaises(RuntimeError):
            win98_import.import_machine(game, existing / 'C')
        self.assertFalse((existing / 'C').exists())
        self.assertEqual(list((existing / 'D').iterdir()), [])
        (existing / 'D').rmdir()
        win98_import.import_machine(game, existing / 'C')
        self.assertEqual((existing / 'D/save.dat').read_bytes(), b'game')

    def test_no_hard_links(self):
        with patch.object(os, 'link', side_effect=OSError(errno.ENOTSUP, 'unsupported')):
            self.export()
        win98_import.import_machine(self.archive, self.target)
        self.assertTrue(win98_c.ready(self.target))


if __name__ == '__main__':
    unittest.main()
