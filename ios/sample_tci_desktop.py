#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Sample one prebuilt desktop test on macOS. No PID or application input."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from benchmark_tci import LAB, copy_drive, validate_drive
from benchmark_tci_desktop import metrics


def stack_counts(text):
    """Turn sample's inclusive call tree into mutually exclusive stack weights."""
    frames = []
    groups, excluded = Counter(), Counter()
    total = imports = 0

    def finish():
        nonlocal imports
        _, name, weight = frames.pop()
        if weight < 0:
            raise ValueError('Inconsistent sample call tree')
        if not weight:
            return
        stack = [f[1] for f in frames] + [name]
        for wait in ('usleep', 'nanosleep', 'kevent_id'):
            if wait in stack:
                excluded[wait] += weight
                return
        # The TUNED whole-region removal path can enter neo98_commit
        # directly. Regular commits may go through both frames.
        commit = next((i for i, name in enumerate(stack)
                       if name in ('memory_region_transaction_commit_x86_64', 'neo98_commit')), None)
        if commit is not None:
            group = 'map_commit'
            index = commit
            if (index >= 3 and stack[index - 1] == 'uc_mem_write'
                    and stack[index - 2].startswith('X86::Application::Store(')
                    and stack[index - 3].startswith('Pe32::Image::BindImports(')):
                imports += weight
        elif 'tb_gen_code_x86_64' in stack:
            group = 'translation'
        elif 'tcg_qemu_tb_exec' in stack:
            group = 'interpreter'
        else:
            group = 'other'
        groups[group] += weight

    # Indentation in the call graph uses depth markers (+ ! : |) and spaces.
    # Subtract each child's inclusive count exactly once, even under recursion.
    for line in text.partition('Call graph:\n')[2].splitlines():
        match = re.match(r'^([ +!:|]*)(\d+) (.*)', line)
        if not match:
            break
        level = len(match[1])
        size = int(match[2])
        symbol = match[3].partition('  (in ')[0]
        if not frames:
            # sample reports "Main Thread" when it observed several queues.
            if not symbol.startswith('Thread_') or not (
                    'com.apple.main-thread' in symbol or ': Main Thread' in symbol):
                continue
            total = size
        elif level <= frames[0][0]:
            break
        while frames and frames[-1][0] >= level:
            finish()
        if frames:
            frames[-1][2] -= size
        frames.append([level, symbol, size])
    while frames:
        finish()
    retained = sum(groups.values())
    if not retained or retained + sum(excluded.values()) != total or not groups['interpreter']:
        raise ValueError(f'Unrecognized main-thread samples (total {total}, retained {retained}, '
                         f'interpreter {groups["interpreter"]})')
    return dict(total=total, excluded=dict(excluded), retained=retained, samples=dict(groups),
                percent={k: round(100 * v / retained, 2) for k, v in groups.items()},
                import_writes_within_map_commit=imports)


def sample(source, variant, save_trace=False):
    binary = LAB / f'system-{variant}'
    if variant not in ('paths', 'tuned') or not binary.is_file() or binary.is_symlink():
        raise ValueError('Build the desktop tests with benchmark_tci_desktop.py first')
    source = validate_drive(source)
    digest = hashlib.sha256(binary.read_bytes()).hexdigest()
    with tempfile.TemporaryDirectory(dir=LAB) as tmp:
        drive = copy_drive(source, tmp)
        trace = Path(tmp) / 'sample.txt'
        with subprocess.Popen([binary, '--disposable-copy', drive], cwd=tmp,
                              env=dict(os.environ, NEO98_CPU='unicorn')) as child:
            try:
                subprocess.run(['/usr/bin/sample', str(child.pid), '300', '1', '-mayDie',
                                '-file', trace], cwd=tmp, timeout=305, check=True)
                if child.wait(timeout=5):
                    raise ValueError('Desktop test failed')
            finally:
                if child.poll() is None:
                    child.kill()
        rows = json.loads((Path(tmp) / 'profile.json').read_text())
        metrics(rows)  # Require two full boots and every accessory check.
        text = trace.read_text(errors='replace')
        if save_trace:
            with tempfile.NamedTemporaryFile(mode='w', dir=LAB, prefix=f'sample-{variant}-',
                                             suffix='.txt', delete=False) as output:
                output.write(text)
                print(output.name)
        report = stack_counts(text)
    report.update(variant=variant, sha256=digest, interval_ms=1,
                  units='Main-thread stack samples after selected waits, not CPU time')
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--drive', type=Path, required=True)
    parser.add_argument('--variant', choices=('paths', 'tuned'), required=True)
    parser.add_argument('--save-trace', action='store_true', help='retain the local sample call tree for inspection')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        result = json.dumps(sample(args.drive, args.variant, args.save_trace), indent=2)
        (LAB / f'sample-{args.variant}.json').write_text(result + '\n')
        print(result)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.error(str(error))
