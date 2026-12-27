#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise Explorer, child processes, ANSI input and menu-launched demos on a clone."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

DEMOS = {
    'DEMO3D': ('NEO98Demo3D', b'D3DDEMO device TnL HAL'),
    'DEMO9': ('D3DPyramid', b'D3DPYR set_pixel_shader=00000000'),
    'STAR16': ('NeoScroll', b'SCROLL depth=16 sprites=96'),
    'GLIDE': ('GlideFixture', b'GLIDE done=00000001'),
    'GLPYR': ('GLPyramid', b'NEO98_ICD_on_Vulkan'),
}
APPLICATIONS = ['calc', 'paint', 'dos', 'notepad']
GAMES = {
    'mshearts': ('AfxFrameOrView', 'Microsoft 网上红心大战'),
    'freecell': ('FreeWClass', '空当接龙'),
    'winmine': ('扫雷', '扫雷'),
    'sol': ('Solitaire', '纸牌'),
}


def run_dialog(program):
    return '2:click=28,587;3:click=98,489;4:ctrl=41;4.25:type=' + program + ';5:key=0d;'


def visible(log, klass, title=''):
    for row in log.splitlines():
        if (row.startswith(b'NEO98 HOST top ') and b'visible=1 ' in row and
                ('class=' + klass + ' title=' + title).encode('gbk') in row):
            return True
    return False


def run(args):
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume = base / 'C'
        clone(args.root.resolve(), volume)

        def check(name, steps, seconds, gpu=False):
            env = dict(environment(volume, 'fex'), NEO98_HOST_SCREEN='1024x768', NEO98_HOST_INPUT=steps)
            if gpu:
                env.update(SDL_VIDEODRIVER='x11', NEO98_GPU='vulkan', NEO98_FRAME_TIMES='1')
            shot = base / (name + '.png')
            proc = subprocess.run([ROOT / 'neo98-arm64', '--drive-c', volume, '--offline', '--no-microphone',
                                   '--no-seamless', '--time-limit', str(seconds), '--screenshot', shot,
                                   '--crash-report-dir', base / 'crashes'], env=env, cwd=ROOT,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=seconds + 45)
            log = proc.stdout
            assert proc.returncode == 124 and shot.exists(), (name, proc.returncode)
            assert b'CPU engine=fex purpose=win32-process' in log
            for error in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed', b'Guest startup failed',
                          b'Vulkan presentation falls back', b'SCROLL error'):
                assert error not in log, (name, error)
            assert re.search(rb'NEO98 Linux state=1 .* error=\s*$', log, re.M), name
            shot.replace(output / shot.name)
            return log

        games = (volume / 'WINDOWS/Start Menu/Programs/附件/游戏').is_dir()
        selected = args.only or APPLICATIONS + (list(DEMOS) if args.demos else []) + (list(GAMES) if games else [])
        if 'calc' in selected:
            steps = run_dialog('calc') + '7:key=33;7.25:key=37;7.5:key=6b;7.7:key=35;8:key=0d;9:tops=2'
            log = check('calc', steps, 10)
            assert visible(log, 'SciCalc', '计算器') and b'class=Static title=42.' in log
            print('Calculator 37 + 5 = 42', flush=True)
        if 'paint' in selected:
            steps = run_dialog('mspaint') + (
                '7.4:click=22,145;7.7:down=93,177;7.85:move=93,112;8:move=138,160;8.15:move=138,100;'
                '8.3:up=138,100;8.6:click=45,171;8.9:down=86,190;9.1:move=222,230;9.3:up=222,230;'
                '10:commit=简体中文;10.3:type=98;10.8:tops=2;11:click=16,145;11.4:move=400,255')
            log = check('paint', steps, 13)
            assert visible(log, 'MSPaintApp') and 'class=Edit title=简体中文98'.encode('gbk') in log
            ppm = subprocess.check_output(['pngtopnm', output / 'paint.png'], stderr=subprocess.DEVNULL)
            header, dims, limit, image = ppm.split(b'\n', 3)
            assert (header, dims, limit) == (b'P6', b'800 600', b'255')
            # Both vertical pencil strokes should remain after the text tool closes.
            for x in (93, 138):
                assert sum(max(image[i:i+3]) < 80 for y in range(116, 152) for dx in (-1, 0, 1)
                           for i in [3 * (800 * y + x + dx)]) >= 30
            print('Paint pencil and Chinese text OK', flush=True)
        if 'dos' in selected:
            steps = run_dialog('command') + (
                '8:type=ver > c:\\neover.txt;8.6:key=0d;9.5:type=ver;10:key=0d;11:tops=1')
            log = check('dos', steps, 13)
            assert visible(log, 'tty', 'MS-DOS') and b'DOSVM start' in log
            version = next((p for p in volume.iterdir() if p.name.lower() == 'neover.txt'), None)
            assert version and b'4.10.2222' in version.read_bytes()
            print('DOS ver 4.10.2222 OK', flush=True)
        if 'notepad' in selected:
            # The save dialog follows the localized font's dialog units.
            # Use its default edit field and button even when their size changes.
            steps = run_dialog('notepad') + (
                '5.1:wait=Notepad;6.5:commit=简体中文;6.8:type=98;7.4:click=22,28@Notepad;'
                '7.7:wait=#32768;8.1:type=a;8.4:wait=#32770;'
                '10:tops=2;11:ctrl=41;11.4:type=C:\\;12:commit=中文验证;12.4:type=.txt;'
                '14:key=0d;17:tops=1')
            log = check('save', steps, 21)
            assert visible(log, 'Notepad', '中文验证')
            assert (volume / '中文验证.txt').read_bytes() == '简体中文98'.encode('gbk')
            clip = base / 'notepad.txt'
            log = check('reopen', (
                '2:click=28,587;3:click=98,489;4:ctrl=41;4.3:type=notepad C:\\;4.8:commit=中文验证;'
                '5.25:type=.txt;6.2:key=0d;8:tops=1;9:ctrl=41;9.3:ctrl=43;10:pbdump=' + str(clip)), 12)
            assert visible(log, 'Notepad', '中文验证') and clip.read_text() == '简体中文98'
            print('Notepad Chinese filename, GBK contents, reopen and UTF-8 clipboard OK', flush=True)
        for i, (name, (klass, renderer)) in enumerate(DEMOS.items()):
            if name not in selected:
                continue
            preview = base / (name + '-running.png')
            later = base / (name + '-next.png')
            steps = ('2:click=28,587;3:move=84,292;4.2:move=163,292;5:move=213,292;5.7:move=321,290;'
                     f'6.1:move=380,287;6.4:click=414,{287 + i*20};10:tops=1;10.2:shot={preview};'
                     f'11.5:shot={later};12:keydown=1b;12.35:keyup=1b;14:tops=1')
            log = check(name, steps, 15, gpu=True)
            before, marker, after = log.partition(b'NEO98 Linux input keydown=1b')
            assert marker and visible(before, klass) and renderer in log, name
            assert visible(after, 'Progman') and not visible(after, klass), name
            assert preview.read_bytes() != later.read_bytes(), (name, 'static picture')
            frames = [int(t) for t in re.findall(rb'NEO98 DISPLAY us=(\d+)', before) if int(t) > 10_000_000]
            assert len(frames) > 75, (name, len(frames))
            preview.replace(output / preview.name)
            print(name, 'Start menu, animation and Esc OK', flush=True)
        for i, (name, (klass, title)) in enumerate(GAMES.items()):
            if name not in selected:
                continue
            menu = base / 'games.png'
            steps = ('2:click=28,587;3:move=84,292;4.2:move=163,292;5:move=213,309;5.8:move=326,309;'
                     '6.2:move=371,309;6.6:move=380,365;7.4:move=442,365;'
                     f'8:shot={menu};8.3:move=486,365;8.6:click=528,{365 + i*20};11:tops=1')
            log = check(name, steps, 12)
            assert visible(log, klass, title), name
            menu.replace(output / menu.name)
            print(title, 'Start menu, Accessories and Games OK', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/desktop')
    parser.add_argument('--only', choices=APPLICATIONS + list(DEMOS) + list(GAMES), nargs='+')
    parser.add_argument('--demos', action='store_true')
    run(parser.parse_args())
