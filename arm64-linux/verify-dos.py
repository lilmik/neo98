#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Real DOS programs via the installed ARM64 host. All writes go to a temporary directory."""
import argparse
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment, win98_c
from test_win98_iso import iso_bytes


def dpmi_batch():
    # The upstream probe returns exactly 42 when all calls and 300 allocations work.
    commands = ['@echo off']
    for args, result in [('', 'PM16'), ('X', 'PM32'), ('E', None), ('C', 'PMEND')]:
        commands.append(r'C:\N98PROBE\DPMICL.COM ' + args)
        if result:
            commands.extend(['if errorlevel 43 goto failed', 'if not errorlevel 42 goto failed',
                             'echo passed > C:\\' + result + '.OUT'])
    commands.extend(['echo passed > C:\\FINISH.OUT', 'goto done', ':failed',
                     'echo failed > C:\\FINISH.OUT', ':done', 'exit'])
    return '\r\n'.join(commands) + '\r\n'


def run(args):
    binary = args.binary.resolve(strict=True)
    args.output.mkdir(parents=True, exist_ok=True)
    results = {}
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        drive = base / 'C'
        clone(args.root.resolve(), drive)
        probes = drive / 'N98PROBE'
        probes.mkdir()
        env = dict(environment(drive, 'fex'), NEO98_HOST_DEADLINE='35', NEO98_KEYMAP='US',
                   NEO98_GPU='software')
        for key in ('NEO98_HOST_ATTACHED', 'NEO98_DOS_MODE', 'NEO98_DOS_MODE_COMMAND'):
            env.pop(key, None)

        def assemble(target, source):
            subprocess.run(['nasm', '-f', 'bin', '-o', probes / target, ROOT / source], check=True)

        def read(file):
            path = win98_c.path(file, drive)
            if not path:
                raise FileNotFoundError(file)
            return path.read_text(encoding='ascii').strip()

        def guest(exe, script, *extra):
            cmd = [binary, '--drive-c', drive, '--offline', '--no-microphone', '--no-seamless',
                   '--desktop', '1024x768', '--crash-report-dir', base / 'crash', '--exe',
                   'C:\\N98PROBE\\' + exe, *extra]
            proc = subprocess.run(cmd, env=dict(env, NEO98_HOST_INPUT=script), cwd=base,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=55)
            log = proc.stdout
            assert proc.returncode == 0 and not any(s in log for s in (b'FAULT BOX', b'CRASHREPORT',
                    b'NEO98 HOST failed')), (exe, proc.returncode)
            # COMMAND.COM returns the status of the last DPMICL.COM even
            # after a successful echo and exit. The probe's success code is 42.
            code = 42 if exe == 'CLIENT.BAT' else 0
            assert f'DOSVM finished code={code} program=1 crashed=0'.encode() in log, exe
            assert (b'NEO98 HOST menu-script quit ok' in log or
                    f'NEO98 HOST exited code={code} '.encode() in log), exe
            return log

        if 'media' in args.only:
            # Match tools/test_dos_cdrom_host.py, including native UTF-8 path names.
            iso = base / '中文 光盘.iso'
            disc = iso_bytes([('IMAGE.TXT', b'from the image')])
            iso.write_bytes(disc)
            batch = ['@echo off']
            for letter, key, text in (('E', 'folder', 'from the folder'), ('F', 'readonly', 'from read only'),
                                      ('G', 'writable', 'from writable')):
                folder = base / key
                folder.mkdir()
                name = key.upper() + '.TXT'
                (folder / name).write_text(text)
                batch.extend([f'type {letter}:\\{name} > c:\\{key}.out', f'echo ok > {letter}:\\new.txt'])
            batch.extend([r'type d:\win98\image.txt > c:\image.out', r'echo done > c:\done.out', 'exit'])
            (probes / 'MEDIA.BAT').write_bytes(('\r\n'.join(batch) + '\r\n').encode())
            guest('MEDIA.BAT', '10:menu=quit', '--cdrom', f'D={iso}', '--cdrom', f'E={base}/folder',
                  '--drive-readonly', f'F={base}/readonly', '--drive', f'G={base}/writable')
            assert read('DONE.OUT') == 'done' and read('IMAGE.OUT') == 'from the image'
            assert read('FOLDER.OUT') == 'from the folder' and read('READONLY.OUT') == 'from read only'
            assert read('WRITABLE.OUT') == 'from writable' and iso.read_bytes() == disc
            for key in ('folder', 'readonly', 'writable'):
                written = [p for p in (base / key).iterdir() if p.name.lower() == 'new.txt']
                assert len(written) == int(key == 'writable'), key
                if written:
                    assert written[0].read_text().strip() == 'ok'
            results['media'] = dict(iso=True, cd_folder=True, read_only=True, writable=True)
            print('DOS ISO, CD folder and file access modes OK', flush=True)

        if 'dpmi' in args.only:
            assemble('DPMICL.COM', 'tools/dos_dpmi_client_fixture.asm')
            (probes / 'CLIENT.BAT').write_bytes(dpmi_batch().encode())
            guest('CLIENT.BAT', '15:menu=quit')
            for name in ('PM16', 'PM32', 'PMEND', 'FINISH'):
                assert read(name + '.OUT') == 'passed', name
            results['dpmi'] = dict(bits=[16, 32], allocated_blocks=300, exit=True)
            print('DOS 16/32-bit DPMI, real mode calls, allocations, exit OK', flush=True)

        if 'mouse' in args.only:
            assemble('STEPS.COM', 'tools/dos_mouse_steps_fixture.asm')
            (probes / 'PLACE.BAT').write_bytes(b'@C:\\N98PROBE\\STEPS.COM P\r\n')
            # The move=...@tty positions address the DOS window's own client.
            steps = ['0:wait=tty', '4:move=324,292@tty', '4.5:key=41', '5:click=324,292@tty', '5.5:key=42']
            steps.extend(f'{6+i/10:.1f}:move=124,292@tty' for i in range(30))
            steps += ['9.5:key=43', '10:key=0d', '13:move=324,292@tty', '14:menu=quit']
            counted = guest('STEPS.COM', ';'.join(steps))

            def notes():
                return {int(line[0]): tuple(map(int, line[1:])) for line in re.findall(
                    r'^at (\d+) (-?\d+) (-?\d+) (-?\d+) (-?\d+)', read('STEPS.TXT'), re.M)}

            result = notes()
            held = b"DOSVM mouse held (the program counts the mouse's steps)"
            assert held in counted and b'DOSVM mouse let go' in counted.split(held, 1)[1]
            dx, dy = (result[2][i] - result[1][i] for i in range(2))
            assert dx <= -5000 and abs(dy) <= 40, (dx, dy)
            placed = guest('PLACE.BAT', '0:wait=tty;4:move=124,152@tty;4.5:key=41;5:click=124,152@tty;'
                           '5.5:move=424,392@tty;6:key=42;6.5:key=0d;9:menu=quit')
            assert b'DOSVM mouse held' not in placed
            result = notes()
            w, h = (result[1][i] - result[0][i] for i in (2, 3))
            assert abs(w-300) <= 2 and abs(h-240) <= 2, (w, h)
            results['mouse'] = dict(relative=[dx, dy], absolute=[w, h], released=True)
            print('DOS mode 12h mouse OK', results['mouse'], flush=True)

        if 'vga' in args.only:
            assemble('VGA.COM', 'arm64-linux/dos-vga.asm')
            before, after = (args.output.resolve() / name for name in ('before.png', 'after.png'))
            for path in (before, after):
                path.unlink(missing_ok=True)
            guest('VGA.COM', f'0:wait=tty;3.5:shot={before};4.5:key=20;6:shot={after};9:key=1b;12:menu=quit')
            timing = win98_c.path('VGA98.BIN', drive)
            assert timing, 'Missing VGA report'
            ticks, frames, rotations, errors = struct.unpack('<4H', timing.read_bytes())
            rate = frames * 18.2065 / max(ticks, 1)
            assert ticks > 90 and 66 < rate < 74 and rotations == 1 and not errors, (ticks, frames, rotations, errors)
            results['vga'] = dict(bios_ticks=ticks, retraces=frames, virtual_hz=round(rate, 2),
                                  palette_changes=rotations, errors=errors)
            print('DOS mode 13h timing and keyboard OK', results['vga'], flush=True)
            colors = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0)]
            for n, path in enumerate((before, after)):
                ppm = subprocess.check_output(['pngtopnm', path], stderr=subprocess.DEVNULL)
                magic, dims, bits, image = ppm.split(b'\n', 3)
                w, h = map(int, dims.split())
                assert magic == b'P6' and bits == b'255' and len(image) == w*h*3
                positions = []
                for rgb in colors[n:] + colors[:n]:
                    # Use the middle scanline of each contiguous color stripe.
                    # Match only pixel-aligned runs. A red row also contains
                    # unaligned 00 FF 00 and 00 00 FF triples.
                    lines = []
                    run = bytes(rgb) * 240
                    for y in range(h):
                        row = image[3*y*w:3*(y+1)*w]
                        if any(row[x:x+len(run)] == run for x in range(0, len(row)-len(run)+1, 48)):
                            lines.append(y)
                    assert len(lines) >= 40, (n, rgb, len(lines))
                    positions.append(lines[len(lines)//2])
                assert all(b-a >= 40 for a, b in zip(positions, positions[1:])), positions
            print('DOS VGA palette rotation and four color stripes OK', flush=True)
    (args.output / 'results.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/dos')
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    checks = ['media', 'dpmi', 'mouse', 'vga']
    parser.add_argument('--only', nargs='+', choices=checks, default=checks)
    run(parser.parse_args())
