#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check X11 native windows and focus only inside a disposable Xvfb display."""
import argparse
import contextlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from guest_drive import ROOT, clone, environment
from linux_x11_test import X11


@contextlib.contextmanager
def keyboard(env, base, pinyin):
    if not pinyin:
        env.update(SDL_IM_MODULE='none', GTK_IM_MODULE='gtk-im-context-simple', XMODIFIERS='@im=none')
        yield
        return
    config = Path(env['XDG_CONFIG_HOME']) / 'fcitx5'
    config.mkdir()
    (config / 'profile').write_text(
        '[Groups/0]\nName=Default\nDefault Layout=us\nDefaultIM=pinyin\n\n'
        '[Groups/0/Items/0]\nName=keyboard-us\nLayout=\n\n'
        '[Groups/0/Items/1]\nName=pinyin\nLayout=\n\n[GroupOrder]\n0=Default\n')
    runtime = base / 'runtime'
    runtime.mkdir(mode=0o700)
    env.update(SDL_IM_MODULE='fcitx', GTK_IM_MODULE='fcitx', XMODIFIERS='@im=fcitx',
               XDG_RUNTIME_DIR=str(runtime), HOME=str(base))
    addons = 'xcb,xim,keyboard,dbus,dbusfrontend,fcitx4frontend,classicui,punctuation,pinyin'
    agent = subprocess.Popen(['fcitx5', '--disable', 'all', '--enable', addons],
                             env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        # The input method must belong to the private D-Bus session started
        # below. Never switch the input method of an existing desktop.
        for attempt in range(50):
            owner = subprocess.run(['dbus-send', '--session', '--print-reply', '--dest=org.freedesktop.DBus',
                                    '/org/freedesktop/DBus', 'org.freedesktop.DBus.GetConnectionUnixProcessID',
                                    'string:org.fcitx.Fcitx5'], capture_output=True, env=env)
            if owner.returncode == 0 and owner.stdout.split()[-1] == str(agent.pid).encode():
                break
            time.sleep(.1)
        else:
            raise RuntimeError('No private Fcitx input method')
        yield
    finally:
        agent.terminate()
        agent.wait(timeout=8)


def set_im(env, name):
    subprocess.run(['fcitx5-remote', '-s', name], env=env, timeout=4, check=True)
    time.sleep(.25)
    actual = subprocess.check_output(['fcitx5-remote', '-n'], env=env, timeout=4).strip()
    assert actual == name.encode(), (name, actual)


def test(args):
    # xvfb-run creates a temporary authority file as well as a separate
    # display. Do not operate the user's active X server.
    if not re.fullmatch(r':\d+', os.environ['DISPLAY']) or 'xvfb-run.' not in os.environ.get('XAUTHORITY', ''):
        raise RuntimeError('Expected a private xvfb-run session')
    x = X11()
    x.require_input()
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume = base / 'C'
        clone(args.root.resolve(), volume)
        dump, clip, ready = base / 'windows', base / 'clip', base / 'ready'
        pasted, selection = base / 'pasted', base / 'selection'
        expected = 'a中文98' if args.pinyin else 'a中文neo98测试'
        transfer = '剪贴板传输，Neo98！'
        commit = '' if args.pinyin else '1:commit=中文Neo98测试;'
        if args.wordpad:
            app, caption, klass = r'C:\Program Files\Accessories\WORDPAD.EXE', '写字板', 'WordPadClass'
        else:
            app, caption, klass = r'C:\WINDOWS\NOTEPAD.EXE', '记事本', 'Notepad'
        inputs = (f'0:wait={klass};0:waitfile={ready};{commit}1.6:ctrl=41;2:ctrl=43;2.5:pbdump={clip};'
                  f'2.7:waitfile={selection};3.5:ctrl=56;4.4:ctrl=41;4.9:ctrl=43;5.5:pbdump={pasted};'
                  '6.5:menu=fullscreen;8:menu=fullscreen;9.5:menu=seamless-windows;11:menu=quit')
        env = dict(environment(volume, 'fex'), SDL_VIDEODRIVER='x11', GDK_BACKEND='x11', GDK_SCALE='1',
                   GDK_DPI_SCALE='1', NEO98_GPU='software', NEO98_APP_MODE='1', NEO98_SEAMLESS_DUMP=str(dump),
                   NEO98_HOST_INPUT=inputs, NEO98_MENU_TRACE='1', NEO98_INPUT_TRACE='1')
        for key in ('NEO98_TEST_UNMAPPED', 'WAYLAND_DISPLAY'):
            env.pop(key, None)
        command = [args.binary, '--drive-c', volume, '--offline', '--no-microphone', '--seamless',
                   '--seamless-windows', '--time-limit', '40', '--exe', app,
                   '--crash-report-dir', base / 'crashes']
        trace = base / 'test.log'
        with keyboard(env, base, args.pinyin), trace.open('wb') as log:
            process = subprocess.Popen(command, cwd=ROOT, env=env, stdout=log, stderr=log)
            try:
                deadline = time.monotonic() + 20
                note = None
                while time.monotonic() < deadline and process.poll() is None:
                    windows = x.windows(process.pid)
                    note = next((w for w in windows if caption in w['title']), None)
                    if note and dump.exists():
                        break
                    time.sleep(.1)
                assert note, f'No native Chinese {caption} window'
                area = re.search(r'area=(-?\d+),(-?\d+),(-?\d+),(-?\d+)', dump.read_text())
                assert area
                left, top, right, bottom = map(int, area.groups())
                assert (note['width'], note['height']) == (((right-left)*3+2)//4, ((bottom-top-24)*3+2)//4)
                # Xvfb has no window manager to focus the client on a click.
                time.sleep(1.0)
                x.x.XSetInputFocus(x.display, note['id'], 2, 0)
                x.click(note['x']+100, note['y'] + (170 if args.wordpad else 100))
                time.sleep(.2)
                assert x.focus() == note['id']
                if args.pinyin:
                    set_im(env, 'keyboard-us')
                x.key('a')
                time.sleep(.12)
                x.key('a', False)
                time.sleep(.2)
                if args.pinyin:
                    set_im(env, 'pinyin')
                    for key in ['z', 'h', 'o', 'n', 'g', 'w', 'e', 'n', 'space']:
                        x.chord(key)
                        time.sleep(.09)
                    set_im(env, 'keyboard-us')
                    x.chord('9')
                    x.chord('8')
                ready.touch()
                time.sleep(1.5)
                x.capture(note['id'], args.output / ('pinyin.png' if args.pinyin else 'seamless.png'))
                # A second GTK process reads and replaces the guest selection.
                # The selection is private to this test even on the virtual display.
                import gi
                gi.require_version('Gtk', '3.0')
                from gi.repository import Gtk, Gdk, GLib
                clipboard = Gtk.Clipboard.get(Gdk.Atom.intern('NEO98_TEST_' + str(process.pid), False))
                deadline = time.monotonic() + 10
                while not clip.exists() and time.monotonic() < deadline:
                    time.sleep(.05)
                assert (clipboard.wait_for_text() or '').lower() == expected, 'Guest to GTK clipboard'
                clipboard.set_text(transfer, -1)
                selection.touch()
                deadline = time.monotonic() + 12
                while not pasted.exists() and time.monotonic() < deadline:
                    GLib.MainContext.default().iteration(False)
                    time.sleep(.01)
                assert pasted.read_text() == transfer, 'GTK to guest clipboard'
                status = process.wait(timeout=42)
                assert status == 0, status
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=15)
        text = trace.read_bytes()
        if clip.read_text().lower() != expected:
            for line in text.splitlines():
                if line.startswith((b'NEO98 SDL input type=3', b'NEO98 Linux input ', b'NEO98 seamless=')):
                    print(line[:88].decode('utf-8', 'replace'))
            raise AssertionError('Expected a physical A key and Chinese IME commit')
        assert b'FAULT BOX' not in text and b'CRASHREPORT' not in text
        assert b'NEO98 seamless=0' in text and b'NEO98 seamless=1' in text
        settings = Path(str(volume) + '.linux-host.ini').read_text()
        assert 'fullscreen = 0' in settings and 'seamless.windows = 0' in settings
        print(caption, 'seamless Chinese window, X11 focus, keyboard, clipboard, fullscreen and saved settings OK')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--binary', type=Path, default=ROOT / 'neo98-arm64')
    parser.add_argument('--wordpad', action='store_true', help='Exercise RichEdit 2.0 in WordPad')
    parser.add_argument('--output', type=Path, default=ROOT / 'build/check/windows')
    parser.add_argument('--pinyin', action='store_true', help='Use a private Fcitx5 process and its pinyin engine')
    parser.add_argument('--inside', action='store_true', help=argparse.SUPPRESS)
    options = parser.parse_args()
    if not options.inside:
        command = ['xvfb-run', '-a', '-s', '-screen 0 1280x960x24 -nolisten tcp']
        if options.pinyin:
            command += ['dbus-run-session', '--']
        command += [sys.executable, __file__, '--inside', str(options.root), '--output', str(options.output)]
        command += ['--binary', str(options.binary.resolve(strict=True))]
        if options.wordpad:
            command.append('--wordpad')
        if options.pinyin:
            command.append('--pinyin')
        env = dict(os.environ, GIO_USE_VFS='local', NO_AT_BRIDGE='1', GDK_BACKEND='x11')
        env.pop('WAYLAND_DISPLAY', None)
        raise SystemExit(subprocess.call(command, env=env))
    test(options)
