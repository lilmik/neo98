#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare unchanged desktop presents and cursor redraws on a private macOS clone.

Run with the host executable and a stopped Neo98 machine folder containing C/.
Requires a graphical session and APFS. No command is sent to a running guest.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def trial(binary, folder, redraw):
    # Clone on the source volume. The host may update the registry at exit.
    with tempfile.TemporaryDirectory(dir=folder.parent, prefix='.present-') as name:
        work = Path(name)
        machine = work / 'machine'
        subprocess.run(['cp', '-cpR', str(folder), str(machine)], check=True)
        (work / 'settings.ini').write_text(f'machine = {machine}\nscale = 1\nonline = 0\n')
        env = {k: v for k, v in os.environ.items() if not k.startswith(('NEO98_', 'SDL_'))}
        env.update(NEO98_SETTINGS_DIR=name, NEO98_LOG_DIR=name, NEO98_LOG_TO_FILE='0',
                   NEO98_HOST_PASTEBOARD='unique', NEO98_FRAME_TIMES='1', NEO98_FRAME_CONTENT='1',
                   NEO98_HOST_DEADLINE='30', NEO98_HOST_INPUT=(
                       '6:move=411,265;8:move=518,281;9:move=579,340;10:menu=quit'))
        if not redraw:
            env['NEO98_REUSE_DESKTOP'] = '1'
        result = subprocess.run([str(binary), '--offline', '--no-microphone', '--desktop', '800x600'],
                                env=env, cwd=work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=45, check=True)
        frames = [(int(t), int(c)) for t, c in re.findall(
            rb'NEO98 DISPLAY us=(\d+) hal=\d+ paced=\d+ changed=(\d+)', result.stdout)]
        assert frames, 'No frame diagnostics from host'
        # Script time starts after host initialization. Use the final four seconds.
        last = frames[-1][0]
        tail = [c for t, c in frames if last - t < 4_000_000]
        assert sum(tail) >= 2, 'Cursor changes were not presented'
        return len(tail), sum(tail)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('machine', type=Path)
    args = parser.parse_args()
    assert (args.machine / 'C').is_dir()
    old, new = [trial(args.binary.resolve(), args.machine.resolve(), flag) for flag in (True, False)]
    print('presents, changed frames:', old, '->', new)
    assert new[0] < old[0] * 0.5, 'Expected fewer repeated presents'
