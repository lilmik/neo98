# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional offline test tools added only to a new, private Chinese Win98 drive."""
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT)]
from build_host_devices import shortcut  # noqa: E402


def add_checks(drive, demo):
    drive = Path(drive)
    folder = drive / 'N98TEST'
    links = drive / 'WINDOWS' / 'Desktop' / '系统测试'
    if folder.exists() or links.exists():
        raise ValueError('This drive already contains test tools')
    if not (drive / 'WINDOWS/EXPLORER.EXE').is_file() or (drive / '.neo98-ansi').read_text().strip() != '936':
        raise ValueError('Use the Simplified Chinese Win98 SE test image')
    folder.mkdir()
    links.mkdir()
    subprocess.run(['i686-w64-mingw32-gcc', '-std=c11', '-Os', '-march=i386', '-mfpmath=387',
                    '-ffreestanding', '-fno-stack-protector', '-nostdlib', '-mwindows', '-s',
                    '-Wl,--entry,_start,--no-insert-timestamp,--subsystem,windows:4.0',
                    str(ROOT / 'ios/tests/cpu98.c'), '-o', str(folder/'CPU98.EXE'),
                    '-luser32', '-lkernel32'], check=True)
    shutil.copyfile(demo, folder / 'DEMO3D.EXE')

    # Use 8.3 paths and ASCII for COMMAND.COM even when Win98 uses a DBCS locale.
    def batch(name, lines):
        text = '\r\n'.join(['@echo off', *lines, 'echo.', 'pause', ''])
        (folder / name).write_bytes(text.encode('ascii'))

    batch('CHECK.BAT', [
        r'echo Neo98 Windows 98 SE>C:\N98TEST\CHECK.TXT',
        r'ver>>C:\N98TEST\CHECK.TXT',
        r'dir C:\WINDOWS\COMMAND.COM>>C:\N98TEST\CHECK.TXT',
        r'dir C:\WINDOWS\SYSTEM\DDRAW.DLL>>C:\N98TEST\CHECK.TXT',
        r'dir C:\WINDOWS\SYSTEM\D3DIM700.DLL>>C:\N98TEST\CHECK.TXT',
        r'type C:\N98TEST\CHECK.TXT',
    ])
    batch('MEMORY.BAT', [
        r'mem>C:\N98TEST\MEMORY.TXT',
        r'type C:\N98TEST\MEMORY.TXT',
    ])
    games = ['WINMINE', 'SOL', 'FREECELL', 'MSHEARTS']
    checks = [r'echo Win98 games>C:\N98TEST\GAMES.TXT']
    for game in games:
        for flag, result in [('', 'FOUND'), ('not ', 'MISSING')]:
            checks.append(fr'if {flag}exist C:\WINDOWS\{game}.EXE echo {game} {result}>>C:\N98TEST\GAMES.TXT')
    batch('GAMES.BAT', checks + [r'type C:\N98TEST\GAMES.TXT'])
    note = (
        "Neo98 系统测试\n\n"
        "双击桌面“系统测试”中的快捷方式。DOS 检查结束后按任意键退出。\n"
        "系统检查会列出版本、命令解释器和 DirectX 文件。\n"
        "内存检查显示 DOS 可用内存。游戏检查确认四个自带游戏的程序文件。\n"
        "x86 检查会计算并校验整数、内存和浮点结果，耗时越短越快。\n"
        "前四项的结果分别保存在 C:\\N98TEST 下的 CHECK.TXT、MEMORY.TXT、GAMES.TXT 和 CPU.TXT。\n"
        "Direct3D 演示中可按 Esc 退出。3DMark2000 可在打开程序菜单中单独启动。\n"
    )
    (folder / 'README.TXT').write_bytes(note.replace('\n', '\r\n').encode('gbk'))
    for title, name in [('系统检查', 'CHECK.BAT'), ('内存检查', 'MEMORY.BAT'), ('游戏检查', 'GAMES.BAT'),
                        ('x86 检查', 'CPU98.EXE'), ('Direct3D 演示', 'DEMO3D.EXE'), ('使用说明', 'README.TXT')]:
        (links / (title + '.lnk')).write_bytes(shortcut('C:\\N98TEST\\' + name, 'C:\\N98TEST', name, depth=3))
    mark = r'C:\Program Files\MadOnion.com\3DMark2000'
    if (drive / 'Program Files/MadOnion.com/3DMark2000/3DMark2000.exe').is_file():
        (links / '3DMark2000.lnk').write_bytes(shortcut(mark + r'\3DMark2000.exe', mark, '3DMark2000', depth=3))
