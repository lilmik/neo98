# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline CPU-Z import checks using synthetic file contents."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from add_cpuz import add_cpuz  # noqa: E402
from ios.tests.test_game_shortcuts import parse_link  # noqa: E402


class AddCpuz(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.machine = root / 'machine'
        self.source = root / 'source'
        self.desktop = self.machine / 'C/WINDOWS/Desktop'
        self.program = self.machine / 'C/N98TEST/CPUZ'
        self.links = self.desktop / '系统测试'
        self.desktop.mkdir(parents=True)
        self.source.mkdir()
        self.exe = self.source / 'cpuz.exe'
        self.exe.write_bytes(b'MZ fake CPU-Z')

    def test_import_existing_test_group_and_repeat(self):
        self.links.mkdir()
        self.program.parent.mkdir()
        original = self.program.parent / 'CPU98.EXE'
        original.write_bytes(b'existing test')
        other_link = self.links / '内存检查.lnk'
        other_link.write_bytes(b'existing shortcut')
        for name in ('cpuz.ini', 'report.txt', 'report.html', 'other.exe'):
            (self.source / name).write_bytes(b'private data')
        (self.source / 'reports').mkdir()
        add_cpuz(self.machine, self.source)
        exe = self.program / 'cpuz.exe'
        link = self.links / 'CPU-Z.lnk'
        self.assertEqual(list(self.program.iterdir()), [exe])
        self.assertEqual(exe.read_bytes(), self.exe.read_bytes())
        self.assertEqual(set(self.links.iterdir()), {other_link, link})
        data = link.read_bytes()
        self.assertEqual(struct.unpack_from('<I', data, 20)[0], 0x1e)
        target = r'C:\N98TEST\CPUZ\cpuz.exe'
        self.assertEqual(parse_link(data), (target, {
            'description': 'CPU-Z',
            'relative': r'..\..\..\N98TEST\CPUZ\cpuz.exe',
            'directory': r'C:\N98TEST\CPUZ',
        }))
        stamps = [path.stat().st_mtime_ns for path in (exe, link)]
        add_cpuz(self.machine, self.source)
        self.assertEqual([path.stat().st_mtime_ns for path in (exe, link)], stamps)
        self.assertEqual(original.read_bytes(), b'existing test')
        self.assertEqual(other_link.read_bytes(), b'existing shortcut')

    def test_creates_missing_test_group(self):
        add_cpuz(self.machine, self.source)
        self.assertTrue((self.program / 'cpuz.exe').is_file())
        self.assertTrue((self.links / 'CPU-Z.lnk').is_file())

    def test_conflicting_shortcut_leaves_program_absent(self):
        self.links.mkdir()
        link = self.links / 'cpu-z.LNK'
        link.write_bytes(b'custom shortcut')
        with self.assertRaisesRegex(ValueError, 'Conflicting file'):
            add_cpuz(self.machine, self.source)
        self.assertEqual(link.read_bytes(), b'custom shortcut')
        self.assertFalse(self.program.exists())

    def test_conflicting_executable_leaves_shortcut_absent(self):
        self.program.mkdir(parents=True)
        exe = self.program / 'CPUZ.EXE'
        exe.write_bytes(b'user executable')
        with self.assertRaisesRegex(ValueError, 'Conflicting file'):
            add_cpuz(self.machine, self.source)
        self.assertEqual(exe.read_bytes(), b'user executable')
        self.assertFalse(self.links.exists())

    def test_case_insensitive_folders_and_executable(self):
        self.program.parent.mkdir()
        folder = self.program.with_name('cpuz')
        folder.mkdir()
        program = folder / 'CPUZ.EXE'
        program.write_bytes(self.exe.read_bytes())
        add_cpuz(self.machine, self.source)
        self.assertEqual(list(self.program.parent.iterdir()), [folder])
        self.assertEqual(list(folder.iterdir()), [program])

    def test_preserves_pif_with_same_title(self):
        self.links.mkdir()
        pif = self.links / 'CPU-Z.PIF'
        pif.write_bytes(b'user shortcut')
        with self.assertRaisesRegex(ValueError, 'Conflicting shortcut'):
            add_cpuz(self.machine, self.source)
        self.assertEqual(pif.read_bytes(), b'user shortcut')
        self.assertFalse(self.program.exists())

    def test_rejects_links_and_missing_source(self):
        self.exe.unlink()
        with self.assertRaisesRegex(ValueError, 'local cpuz.exe'):
            add_cpuz(self.machine, self.source)
        outside = self.source / 'other.exe'
        outside.write_bytes(b'user file')
        self.exe.symlink_to(outside)
        with self.assertRaisesRegex(ValueError, 'local cpuz.exe'):
            add_cpuz(self.machine, self.source)
        self.exe.unlink()
        self.exe.write_bytes(b'MZ fake CPU-Z')
        self.links.symlink_to(self.source, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'local directory'):
            add_cpuz(self.machine, self.source)
        self.assertFalse(self.program.exists())
        self.assertFalse((self.source / 'CPU-Z.lnk').exists())


if __name__ == '__main__':
    unittest.main()
