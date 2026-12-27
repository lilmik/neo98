#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Edit, save and reopen Chinese DOC, RTF and BMP files with the user's own Win98 programs."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

# Include a character whose GBK trail byte is 5C and an ASCII suffix.
TEXT = '中文文档测试' + b'\x81\x5c'.decode('gbk') + 'A98'
PAINT = ('0:wait=MSPaintApp;2.4:click=22,145;2.7:down=93,177;2.85:move=93,112;3:move=138,160;'
         '3.15:move=138,100;3.3:up=138,100;3.6:click=45,171;3.9:down=86,190;4.1:move=222,230;'
         '4.3:up=222,230;5:commit=简体中文;5.3:type=98;6:click=16,145;6.4:move=400,255;'
         '7:ctrl=53;7.4:wait=#32770;9.5:ctrl=41;9.8:type=C:\\;10.4:commit=画图存档;10.8:type=.bmp;'
         '11.4:key=0d;13.5:tops=1;14.5:menu=quit')


def check_bitmap(bmp, shot):
    buf = bmp.read_bytes()
    assert buf[:2] == b'BM' and struct.unpack_from('<I', buf, 10)[0] == 54
    width, height, _, bpp, compression = struct.unpack_from('<iiHHI', buf, 18)
    assert (width, height, bpp, compression) == (400, 300, 24, 0)
    assert len(buf) == 54 + 3 * width * height
    # Compare the pencil strokes and committed text in the saved BMP against
    # the same rectangle displayed by a new instance of Paint. Both are monochrome.
    magic, dims, peak, rgb = subprocess.check_output(['pngtopnm', shot], stderr=subprocess.DEVNULL).split(b'\n', 3)
    assert (magic, dims, peak) == (b'P6', b'800 600', b'255')
    ink = [0, 0]
    for y in range(28, 157):
        source = 54 + (height - 1 - y) * width * 3
        target = ((65 + y) * 800 + 66) * 3
        row = buf[source:source+450]
        assert row == rgb[target:target+450], (y, 'reopened Paint document changed')
        ink[int(y >= 119)] += row.count(b'\0\0\0')
    assert ink[0] >= 140 and ink[1] >= 160, ink
    return dict(size=[width, height], bpp=bpp, matched_pixels=129*150, ink=ink)


def run(args):
    binary = args.binary.resolve(strict=True)
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    rows = {}
    for engine in args.cpu:
        with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
            base = Path(tmp)
            volume = base / 'c'
            clone(args.root.resolve(), volume)
            env = dict(environment(volume, engine), NEO98_GPU='software', NEO98_APP_MODE='1',
                       NEO98_HOST_DEADLINE='32', NEO98_HOST_SCREEN='1024x768')
            results = {}
            rows[engine] = results

            def guest(app, steps, doc=''):
                exe = app + '.EXE'
                cmd = [binary, '--drive-c', volume, '--offline', '--no-microphone', '--no-seamless',
                       '--desktop', '800x600', '--crash-report-dir', base / 'crashes',
                       '--exe', 'C:\\Program Files\\Accessories\\' + exe]
                if doc:
                    cmd.extend(['--command', exe + ' C:\\' + doc])
                p = subprocess.run(cmd, cwd=base, env=dict(env, NEO98_HOST_INPUT=steps),
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=55)
                log = p.stdout
                assert p.returncode == 0 and b'NEO98 HOST menu-script quit ok' in log, (exe, p.returncode)
                assert b'CPU engine=' + engine.encode() + b' purpose=win32-process' in log
                assert not any(s in log for s in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed'))
                return log

            for fmt in ('doc', 'rtf'):
                if fmt not in args.only:
                    continue
                # WordPad defaults to the installed Word 6 converter. It
                # needs a worker thread and the actual input language.
                name = '写字验证' if fmt == 'rtf' else '默认格式'
                document = volume / (name + '.' + fmt)
                assert not document.exists()
                copied = base / (fmt + '-wordpad.txt')
                prefix = engine + ('-doc' if fmt == 'doc' else '')
                image = out / (prefix + '-wordpad.png')
                choose = '5.5:click=383,300;6:click=235,331;6.6:click=316,277;' if fmt == 'rtf' else ''
                suffix = '8:type=.rtf;' if fmt == 'rtf' else ''
                log = guest('WORDPAD', f'0:wait=WordPadClass;1.5:commit={TEXT};2.7:ctrl=41;3:ctrl=43;'
                            f'3.4:pbdump={copied};3.7:shot={image};4:ctrl=53;4.3:wait=#32770;'
                            f'{choose}7:ctrl=41;7.25:type=C:\\;7.6:commit={name};{suffix}'
                            '9:key=0d;12.5:tops=1;13:menu=quit')
                assert copied.read_text() == TEXT, 'RichEdit input changed the selected text'
                assert ('class=WordPadClass title=' + name).encode('gbk') in log
                content = document.read_bytes()
                if fmt == 'rtf':
                    assert content.startswith(br'{\rtf1') and br'\ansicpg936' in content
                else:
                    assert content.startswith(bytes.fromhex('d0cf11e0a1b11ae1'))
                    assert 'WordDocument'.encode('utf-16le') in content
                copied.unlink()
                reopened = out / (prefix + '-reopened.png')
                guest('WORDPAD', '0:wait=WordPadClass;3:tops=1;3.5:ctrl=41;4:ctrl=43;'
                      f'5:pbdump={copied};5.5:shot={reopened};6:menu=quit', document.name)
                actual = copied.read_text().rstrip('\r\n')
                assert actual == TEXT, (fmt, 'The reopened document changed the selected text', actual[:80])
                results[fmt] = dict(characters=len(TEXT), size=len(content), cp936=True, clipboard=True, reopened=True)
                print(engine, 'WordPad input, CP936', fmt.upper(), 'reopen and UTF-8 clipboard OK', flush=True)

            if 'bmp' in args.only:
                bmp = volume / '画图存档.bmp'
                assert not bmp.exists()
                log = guest('MSPAINT', PAINT)
                assert 'class=MSPaintApp title=画图存档'.encode('gbk') in log
                image = out / (engine + '-paint.png')
                guest('MSPAINT', f'0:wait=MSPaintApp;3:tops=1;4:shot={image};5:menu=quit', bmp.name)
                results['bmp'] = check_bitmap(bmp, image)
                print(engine, 'Paint saved and reopened', results['bmp'], flush=True)
    (out / 'results.json').write_text(json.dumps(rows, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/documents')
    parser.add_argument('--cpu', nargs='+', choices=['fex', 'unicorn'], default=['fex'])
    parser.add_argument('--only', nargs='+', choices=['doc', 'rtf', 'bmp'], default=['doc', 'rtf', 'bmp'])
    run(parser.parse_args())
