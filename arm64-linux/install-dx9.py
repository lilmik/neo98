#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Create a separate DirectX 9.0c machine. Never overwrite an installed drive."""
import argparse
import fcntl
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from guest_drive import ROOT, clone, environment, win98_c
sys.path.insert(0, str(ROOT))
from build_host_devices import shortcut
from dx9_tree import PACKAGE_SHA256


def install(volume, redist):
    if win98_c.sha256(redist) != PACKAGE_SHA256:
        raise ValueError('Expected the pinned DirectX 9.0c October 2006 redistributable')
    if win98_c.path('DXTEMP', volume) or win98_c.path('WINDOWS/WININIT.INI', volume):
        raise ValueError('DXTEMP already exists or a restart is pending')
    stage = volume / 'DXTEMP'
    stage.mkdir()
    subprocess.run(['cabextract', '-q', '-d', stage, redist], check=True)
    env = environment(volume, 'fex')

    def run(*extra):
        result = subprocess.run([ROOT / 'neo98-arm64', '--drive-c', volume, '--offline',
                                 '--no-microphone', '--no-seamless', '--crash-report-dir',
                                 volume.parent / 'crashes', *extra], env=env, cwd=ROOT,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
        if any(msg in result.stdout for msg in [b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed']):
            raise RuntimeError('DirectX guest failed')
        return result

    setup = run('--exe', r'C:\DXTEMP\DXSETUP.EXE', '--command', 'DXSETUP.EXE /silent', '--time-limit', '150')
    # Some releases of the host return 0 on a guest-requested restart.
    # Require DXSETUP's own success record and the queued replacements.
    summary = win98_c.path('WINDOWS/DirectX.log', volume)
    result = re.findall(rb'Installation ended with value [^\r\n]+', summary.read_bytes()) if summary else []
    if (setup.returncode not in (0, 1) or not result or b'Installation succeeded' not in result[-1]
            or not win98_c.path('WINDOWS/WININIT.INI', volume)):
        message = result[-1].decode('ascii', 'replace') if result else 'no installation record'
        raise RuntimeError(f'No restart pending after DXSETUP (status {setup.returncode}, {message})')
    boot = run('--time-limit', '9')
    if boot.returncode != 124 or not re.search(
            rb'WININIT done lines=\d+ renamed=[1-9]\d* deleted=\d+ skipped=0 failed=0', boot.stdout):
        raise RuntimeError('WININIT did not complete the installation')
    shutil.rmtree(stage)


def verify(volume):
    log = win98_c.path('WINDOWS/DirectX.log', volume)
    if not log or b'Installation ended with value 1 = Installation succeeded need restart' not in log.read_bytes():
        raise ValueError('Missing DirectX setup success record')
    if win98_c.path('WINDOWS/WININIT.INI', volume) or not win98_c.journal(volume).stat().st_size:
        raise ValueError('Missing registry or pending WININIT processing')
    for name in ('ddraw.dll', 'd3d8.dll', 'd3d9.dll', 'd3dx9_31.dll', 'dsound.dll', 'dinput8.dll'):
        file = win98_c.path('WINDOWS/SYSTEM/' + name, volume)
        if not file or not file.stat().st_size:
            raise ValueError('Missing ' + name)


def demos(volume):
    dest = volume / 'NEODEMO'
    menu = win98_c.path('WINDOWS/Start Menu/Programs', volume) / 'Neo98 图形演示'
    dest.mkdir()
    menu.mkdir()
    games = [('STAR16', 'DirectDraw 2D 星空'), ('DEMO3D', 'Direct3D 7 立体场景'),
             ('DEMO9', 'Direct3D 9 着色器'), ('GLPYR', 'OpenGL 旋转金字塔'),
             ('GLIDE', 'Glide 2 网格')]
    for name, title in games:
        exe = name + '.EXE'
        shutil.copy2(ROOT / 'build/check/graphics' / exe, dest / exe)
        target = 'C:\\NEODEMO\\' + exe
        (menu / (title + '.lnk')).write_bytes(shortcut(target, r'C:\NEODEMO', 'Esc to exit', depth=4))


def classic_games(volume):
    """Let the original Windows Optional Components installer create the links and registry entries."""
    inf = win98_c.path('WINDOWS/INF/APPLETPP.INF', volume)
    if not inf or b'[games]' not in inf.read_bytes().lower():
        raise ValueError('This installation has no Windows Games component')
    command = r'RUNDLL.EXE C:\WINDOWS\SYSTEM\SETUPX.DLL,InstallHinfSection games 64 C:\WINDOWS\INF\APPLETPP.INF'
    result = subprocess.run([ROOT / 'neo98-arm64', '--drive-c', volume, '--offline', '--no-microphone',
                             '--no-seamless', '--crash-report-dir', volume.parent / 'crashes',
                             '--time-limit', '180', '--exe', r'C:\WINDOWS\RUNDLL.EXE', '--command', command],
                            cwd=ROOT, env=environment(volume, 'fex'), timeout=225,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if (result.returncode != 0 or b'NEO98 HOST exited code=0 ' not in result.stdout or
            any(s in result.stdout for s in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed'))):
        raise RuntimeError('Windows Games setup did not finish on the clone')
    for exe, title in [('winmine', '扫雷'), ('sol', '纸牌'), ('freecell', '空当接龙'),
                       ('mshearts', '红心大战'), ('cards', None)]:
        leaf = exe + ('.exe' if title else '.dll')
        cab = 'WIN98_72.CAB' if title else 'WIN98_66.CAB'
        source = win98_c.path('WINDOWS/OPTIONS/CABS/' + cab, volume)
        dest = win98_c.path(('WINDOWS/' if title else 'WINDOWS/SYSTEM/') + leaf, volume)
        original = subprocess.run(['cabextract', '-q', '-p', '-F', leaf, source],
                                  capture_output=True, check=True).stdout
        if not dest or not original.startswith(b'MZ') or dest.read_bytes() != original:
            raise ValueError('Windows Games file mismatch: ' + leaf)
        if title and not win98_c.path('WINDOWS/Start Menu/Programs/附件/游戏/' + title + '.lnk', volume):
            raise ValueError('Missing menu shortcut for ' + title)
    print('Windows Games installer completed, 5 files match the CABs and 4 shortcuts are present')
    finish_games(volume)


def finish_games(volume):
    """Complete the original per-user setup on the first Explorer logon."""
    with tempfile.TemporaryDirectory(dir=ROOT / 'build') as tmp:
        temp = Path(tmp)
        env = dict(environment(temp / 'private', 'fex'), NEO98_WIN98_ROOT=str(volume),
                   NEO98_HOST_INPUT='0:wait=Progman;0:wait=Shell_TrayWnd;4:menu=quit')
        result = subprocess.run([ROOT / 'neo98-arm64', '--drive-c', volume, '--offline', '--no-microphone',
                                 '--no-seamless', '--crash-report-dir', temp / 'crashes', '--time-limit', '60'],
                                cwd=ROOT, env=env, timeout=90, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if (result.returncode or b'wait=Shell_TrayWnd reached' not in result.stdout or
                b'NEO98 HOST menu-script quit ok' not in result.stdout or
                any(s in result.stdout for s in (b'FAULT BOX', b'CRASHREPORT', b'NEO98 HOST failed'))):
            raise RuntimeError('Windows could not finish the new user profile')
        print('Explorer and the Windows Games personal settings are ready')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    how = parser.add_mutually_exclusive_group(required=True)
    how.add_argument('--redist', type=Path, help='Install the local redistribution package on the clone')
    how.add_argument('--installed', action='store_true', help='Clone a previously installed 9.0c drive')
    parser.add_argument('--demos', action='store_true')
    parser.add_argument('--games', action='store_true', help='Install the optional Games component from the original local CABs')
    args = parser.parse_args()
    os.umask(0o077)
    source = args.source.resolve(strict=True)
    target = args.destination.absolute()
    if source in target.resolve().parents or target.exists() or target.is_symlink():
        raise FileExistsError(target)
    target.parent.mkdir(exist_ok=True, parents=True)
    journal = win98_c.journal(target)
    if journal.exists() or journal.is_symlink():
        raise FileExistsError(journal)
    with tempfile.TemporaryDirectory(dir=target.parent, prefix='.dx9-') as td:
        volume = Path(td) / 'C'
        with Path(str(source) + '.host-lock').open('a+b') as lock:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                raise SystemExit('Close the source drive first')
            clone(source, volume)
        if args.redist:
            install(volume, args.redist.resolve(strict=True))
        verify(volume)
        if args.games:
            classic_games(volume)
        if args.demos:
            demos(volume)
        # Make the complete drive visible only after its registry is present.
        os.link(win98_c.journal(volume), journal)
        try:
            if target.exists() or target.is_symlink():
                raise FileExistsError(target)
            volume.rename(target)
        except BaseException:
            if journal.samefile(win98_c.journal(volume)):
                journal.unlink()
            raise
    print(f'Installed Windows 98 SE / DirectX 9.0c at {target}')


if __name__ == '__main__':
    main()
