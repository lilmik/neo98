# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline tests for Win98 desktop links. No game files required."""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from game_shortcuts import add_links, game_link  # noqa: E402


class GameShortcuts(unittest.TestCase):
    def test_dos_entries_use_matching_pifs_and_keep_user_settings(self):
        with tempfile.TemporaryDirectory() as tmp:
            machine = Path(tmp)
            desktop = machine / 'C/WINDOWS/Desktop'
            desktop.mkdir(parents=True)
            games = desktop / '游戏'
            for name in ('SWD/Play.bat', 'SWD/RPG.EXE', 'SWD2/SWD2.EXE', 'SWDA/SWDA.EXE'):
                program = machine / 'D' / name
                program.parent.mkdir(parents=True, exist_ok=True)
                program.touch()

            def pif(command, directory):
                header = bytearray(0x171)
                header[0x24:0x24 + len(command)] = command
                header[0x65:0x65 + len(directory)] = directory
                return bytes(header) + b'MICROSOFT PIFEX\0' + bytes(6)

            play = pif(br'D:\SWD\PLAY.BAT', br'D:\SWD')
            (machine / 'D/SWD/PLAY.PIF').write_bytes(play)
            (machine / 'D/SWD2/SWD2.PIF').write_bytes(pif(br'D:\SWD2\SWD2.EXE', br'D:\WRONG'))
            (machine / 'D/SWDA/SWDA.PIF').write_bytes(pif(br'D:\SWDA\OTHER.EXE', br'D:\SWDA'))
            add_links(machine)
            self.assertEqual(len(list(games.iterdir())), 2)
            self.assertIn(br'D:\SWD2\SWD2.EXE', (games / '轩辕剑贰.lnk').read_bytes())
            self.assertIn(br'D:\SWDA\SWDA.EXE', (games / '轩辕剑外传·枫之舞.lnk').read_bytes())
            (machine / 'D/SWD/ASMDRV.EXE').touch()
            add_links(machine)
            first = games / '轩辕剑.pif'
            self.assertEqual(first.read_bytes(), play)
            first.write_bytes(b'custom settings')
            add_links(machine)
            self.assertEqual(first.read_bytes(), b'custom settings')
            self.assertEqual(len(list(games.iterdir())), 3)

    def test_cross_drive_and_existing_links(self):
        with tempfile.TemporaryDirectory() as tmp:
            machine = Path(tmp)
            desktop = machine / 'C/WINDOWS/Desktop'
            desktop.mkdir(parents=True)
            games = desktop / '游戏'
            for name in ('EKD/REKO3.COM', 'CHANGOO/SHIN.exe', 'Elemarts/FT.exe'):
                program = machine / 'D' / name
                program.parent.mkdir(parents=True)
                program.write_bytes(b'test')
            (desktop / '蜡笔小新.lnk').write_bytes(b'custom')
            add_links(machine)
            self.assertFalse((games / '魔法少年.lnk').exists())
            self.assertEqual((desktop / '蜡笔小新.lnk').read_bytes(), b'custom')
            link = games / '三国志英杰传.lnk'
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
            self.assertTrue((games / '魔法少年.lnk').exists())

    def test_group_existing_and_keep_separate_editions(self):
        with tempfile.TemporaryDirectory() as tmp:
            machine = Path(tmp)
            desktop = machine / 'C/WINDOWS/Desktop'
            games = desktop / '游戏'
            games.mkdir(parents=True)
            for name in ('D/EKD/REKO3.COM', 'D/CHANGOO/SHIN.exe', 'D/SHINTW/SHIN.exe', 'C/PAL98/PAL.EXE'):
                target = machine / name
                target.parent.mkdir(parents=True)
                target.write_bytes(b'test')
            (games / '纸牌.lnk').write_bytes(b'original')
            (desktop / '蜡笔小新.lnk').write_bytes(game_link('CHANGOO', 'SHIN.exe', 4))
            pif = b'D:\\EKD\\REKO3.COM\0user settings'
            (desktop / '三国志英杰传.pif').write_bytes(pif)
            pal = b'C:\\PAL98\\PAL.EXE\0' + struct.pack('<H', 19) + b'..\\..\\PAL98\\PAL.EXE'
            (desktop / '仙剑奇侠传98.lnk').write_bytes(pal)
            add_links(machine)
            first = {p.name: p.read_bytes() for p in games.iterdir()}
            add_links(machine)
            self.assertEqual(first, {p.name: p.read_bytes() for p in games.iterdir()})
            self.assertEqual(list(desktop.iterdir()), [games])
            self.assertEqual(len(first), 5)
            self.assertEqual(first['纸牌.lnk'], b'original')
            self.assertEqual(first['三国志英杰传.pif'], pif)
            self.assertIn(b'D:\\CHANGOO\\SHIN.exe', first['蜡笔小新（粤语）.lnk'])
            self.assertIn(b'D:\\SHINTW\\SHIN.exe', first['蜡笔小新（台配国语）.lnk'])
            self.assertTrue(first['仙剑奇侠传98.lnk'].endswith(b'..\\..\\..\\PAL98\\PAL.EXE'))


if __name__ == '__main__':
    unittest.main()
