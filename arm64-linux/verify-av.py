#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check DirectInput and measure DirectSound via a local, silent SDL device."""
import argparse
from array import array
import contextlib
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import time

from guest_drive import ROOT, clone, environment

CASES = {
    'KEYBD': '1.1:keydown=41;1.4:keyup=41;1.6:keydown=a3;1.8:keyup=a3',
    'MOUSE': '1.3:move=100,100;1.6:move=200,100;1.8:down=200,100;2.2:up=200,100',
    'SOUND': '', 'SOUND3D': '', 'STREAM': '', 'NOTIFY': '', 'VOICES': '',
}


def check_samples(name, tap, log, driver, rate=44100):
    assert f'NEO98 AUDIO driver={driver} rate=44100 channels=2'.encode() in log
    samples = array('h', tap.read_bytes())
    assert samples and len(samples) % 2 == 0 and max(samples) > 500
    stats = {k.decode(): int(v, 16) for k, v in re.findall(
        rb'^OutputDebugString (?:DSOUND|D3D|DSTREAM) (\w+)=([0-9a-f]+)\r?$', log, re.M)}
    assert stats['done'] == 1
    if name == 'SOUND':
        assert stats['loop_wraps'] >= 4 and stats['loop_advances'] >= 45
        ratio = stats['loop_travelled'] / stats['loop_expected']
        assert .94 < ratio < 1.06 and stats['loop_longest_stall'] < 4, stats
        print(f'loop cursor {ratio:.3f} of expected, {stats["loop_wraps"]} wraps')
    elif name == 'STREAM':
        for kind in ('old', 'new', 'soft', 'primary'):
            assert stats[kind + '_frames'] > 100000
            for field in ('failures', 'resyncs', 'late'):
                assert stats[kind + '_' + field] == 0, (kind, field, stats[kind + '_' + field])
        print('4 audio streams with no errors, resyncs or late writes')
    elif name == 'SOUND3D':
        # The fixture moves a mono source once a second. Measure the
        # steady middle of each phase, clear of host callback boundaries.
        first = next(i for i, n in enumerate(samples) if abs(n) > 50) & ~1
        def rms(phase, channel):
            i = first + (phase * rate + rate//4) * 2 + channel
            data = samples[i:i+rate:2]
            assert len(data) == rate//2
            return round(math.sqrt(sum(x*x for x in data) / len(data)))
        front, left, right, far, near = [(rms(k, 0), rms(k, 1)) for k in range(5)]
        assert min(front) > 1000 and abs(front[0] - front[1]) < max(front) * .1
        assert left[0] > max(500, left[1] * 4) and right[1] > max(500, right[0] * 4)
        assert 0 < max(far) < min(front) / 8 and min(near) > max(far) * 4
        print('3D stereo RMS (front, left, right, far, near)', front, left, right, far, near)


@contextlib.contextmanager
def record_monitor(output):
    if not output:
        yield
        return
    sock = Path(os.environ['XDG_RUNTIME_DIR']) / 'pulse/native'
    if (os.environ.get('NEO98_PRIVATE_AUDIO_BUS') != '1' or not sock.is_socket()
            or os.environ.get('PULSE_SERVER') != 'unix:' + str(sock)
            or os.environ.get('PULSE_SINK') != 'neo98-silent'):
        raise ValueError('Use verify-pipewire.sh for this test')
    # Only record the null sink in the private graph. Never open a real
    # recording device or the user's desktop audio session.
    cmd = ['parec', '--server=unix:' + str(sock), '--device=neo98-silent.monitor',
           '--raw', '--rate=48000', '--channels=2', '--format=s16le', '--latency-msec=40']
    with output.open('wb') as f, subprocess.Popen(cmd, stdout=f) as proc:
        try:
            time.sleep(.3)
            assert proc.poll() is None
            yield
            time.sleep(.2)
            assert proc.poll() is None
        finally:
            proc.terminate()
            proc.wait(timeout=5)


def run(args):
    fixtures = ROOT / 'build/check/av'
    if any(not (fixtures / (name + '.EXE')).exists() for name in CASES):
        subprocess.run(['bash', 'arm64-linux/build-av.sh'], cwd=ROOT, check=True)
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        base = Path(tmp)
        volume, report = base / 'win98', base / 'report'
        clone(args.root.resolve(), volume)
        report.mkdir()
        apps = volume / 'AVCHECK'
        apps.mkdir()
        for name in (args.only or CASES):
            exe = name + '.EXE'
            shutil.copyfile(fixtures / exe, apps / exe)
            tap = base / (name + '.pcm')
            env = dict(environment(volume, args.cpu), NEO98_HOST_INPUT=CASES[name], NEO98_AUDIO_TAP=str(tap))
            monitor = base / 'monitor.pcm' if args.private_monitor else None
            if monitor:
                env['SDL_AUDIODRIVER'] = 'pulseaudio'
            with record_monitor(monitor):
                proc = subprocess.run([ROOT / 'neo98-arm64', '--drive-c', volume, '--drive', 'E=' + str(report),
                                       '--offline', '--no-microphone', '--no-seamless', '--time-limit', '35',
                                       '--crash-report-dir', base / 'crash', '--exe', 'C:\\AVCHECK\\' + exe],
                                      cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=65)
            log = proc.stdout
            status = re.search(rb'NEO98 HOST exited code=(\d+) ', log)
            assert proc.returncode == 0 and status and status[1] == b'0', (name, proc.returncode, status)
            assert b'CPU engine=' + args.cpu.encode() + b' purpose=win32-process' in log
            assert b'FAULT BOX' not in log and b'CRASHREPORT' not in log
            if name in ('SOUND', 'STREAM', 'SOUND3D'):
                check_samples(name, tap, log, env['SDL_AUDIODRIVER'])
                if monitor:
                    check_samples(name, monitor, log, env['SDL_AUDIODRIVER'], rate=48000)
                    print('PipeWire 48 kHz stereo monitor OK', flush=True)
            elif name == 'NOTIFY':
                rows = dict(struct.iter_unpack('<II', (report / 'NOTIFY.BIN').read_bytes()))
                expected = dict.fromkeys(range(23), 0)
                # An ordinary buffer has no notify interface. Invalid positions
                # and changing positions while playing must also be rejected.
                expected.update({3: 0x80004002, 6: 1, 8: 0x80070057, 11: 0x88780032})
                assert rows == expected, rows
            elif name == 'VOICES':
                rows = dict(struct.iter_unpack('<II', (volume / 'VOICES.BIN').read_bytes()))
                assert rows[10000] == rows[10001] == 63 and rows[10003] == 192
                assert not any(value for key, value in rows.items() if key < 10000)
            print(name, 'OK', flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--cpu', choices=('fex', 'unicorn'), default='fex')
    parser.add_argument('--only', choices=CASES, nargs='+')
    parser.add_argument('--private-monitor', action='store_true', help=argparse.SUPPRESS)
    run(parser.parse_args())
