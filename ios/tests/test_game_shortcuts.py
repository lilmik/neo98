# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline tests for Win98 desktop links. No game files required."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from game_shortcuts import add_links  # noqa: E402


class GameShortcuts(unittest.TestCase):
    def test_cross_drive_and_existing_links(self):
        with tempfile.TemporaryDirectory() as tmp:
            machine = Path(tmp)
            desktop = machine / 'C/WINDOWS/Desktop'
            desktop.mkdir(parents=True)
            for name in ('EKD/REKO3.COM', 'CHANGOO/SHIN.exe', 'Elemarts/FT.exe'):
                program = machine / 'D' / name
                program.parent.mkdir(parents=True)
                program.write_bytes(b'test')
            (desktop / '蜡笔小新.lnk').write_bytes(b'custom')
            add_links(machine)
            self.assertFalse((desktop / '魔法少年.lnk').exists())
            self.assertEqual((desktop / '蜡笔小新.lnk').read_bytes(), b'custom')
            link = desktop / '三国志英杰传.lnk'
            data = link.read_bytes()
            self.assertEqual(struct.unpack_from('<I', data, 20)[0], 0x17)
            info = 78 + struct.unpack_from('<H', data, 76)[0]
            ids = data[78:info]
            self.assertIn(b'#D:\\\0', ids)
            self.assertIn(b'EKD\0', ids)
            self.assertIn(b'REKO3.COM\0', ids)
            self.assertIn(b'D:\\EKD\\REKO3.COM\0', data[info:])
            self.assertTrue(data.endswith(b'D:\\EKD' + bytes(4)))
            link.rename(link.with_suffix('.pif'))
            for name in ('game00.dat', 'game01.dat', 'Arts.dat'):
                (machine / 'D/Elemarts' / name).touch()
            add_links(machine)
            self.assertFalse(link.exists())
            self.assertTrue((desktop / '魔法少年.lnk').exists())


if __name__ == '__main__':
    unittest.main()
