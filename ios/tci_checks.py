# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the fast, guest-independent CPU checks from test-core.sh for each TCI build."""
from __future__ import annotations

import os
from pathlib import Path
import shlex
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
SOURCES = (
    'ios/tests/test_cpu_arithmetic.cpp',
    'ios/tests/test_cpu_budget.cpp',
    'ios/tests/test_cpu_exit.cpp',
    'ios/tests/test_cpu_memory.cpp',
    'ios/tests/tci_paths.cpp',
    'tools/test_cpu_nested_run.cpp',
    'tools/test_cpu_code_flush.cpp',
    'tools/test_cpu_self_patch.cpp',
    'tools/test_cpu_segment_load.cpp',
)


def _escape(path: Path) -> str:
    return str(path).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')


def verify(lab: Path, libraries: dict[str, Path]) -> list[str]:
    """Compile each test once, then link and check it against every backend."""
    out = lab / 'checks'
    out.mkdir(parents=True, exist_ok=True)
    includes = shlex.join([f'-I{ROOT / d}' for d in (
        'src', 'tools', 'build/ios/macosx/unicorn/include')]).replace('$', '$$')
    # Several tests execute guest code inside assert(), so keep assertions enabled.
    ninja = [
        'rule compile',
        f'  command = xcrun clang++ -std=c++17 -O2 -UNDEBUG {includes} -MMD -MF $out.d -c $in -o $out',
        '  depfile = $out.d',
        '  deps = gcc',
        'rule link',
        '  command = xcrun clang++ -Wl,-dead_strip $in -lz -framework Foundation -framework Metal -o $out',
    ]
    names = []
    for source in SOURCES:
        name = Path(source).stem
        names.append(name)
        ninja.append(f'build {name}.o: compile {_escape(ROOT / source)}')
        for backend, library in libraries.items():
            ninja.append(f'build {backend}-{name}: link {name}.o {_escape(library)}')
    (out / 'build.ninja').write_text('\n'.join(ninja) + '\n')
    subprocess.run(['ninja', '-j', '4', '--quiet'], cwd=out, stdout=sys.stderr, check=True)
    env = dict(os.environ, NEO98_CPU='unicorn')
    for backend in libraries:
        for name in names:
            subprocess.run([out / f'{backend}-{name}'], cwd=out, env=env, timeout=15,
                           stdout=subprocess.DEVNULL, check=True)
    return names
