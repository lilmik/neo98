#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Measure Win98 desktop and accessory startup with the mobile runtime on Apple silicon."""
import argparse
import json
import os
from pathlib import Path
import shutil
import statistics
import subprocess
import sys
import tempfile

from simulator import BUILD, ROOT, sha


def instrument_source(source, directory):
    """Build private measurement objects without changing the app's interpreter."""
    from dependencies import replace_once, write
    text = source.read_text()
    if source.name == 'tci.c':
        text = replace_once(text, '/* Interpret pseudo code in tb. */', 'uint64_t neo98_profile_entries;')
        marker = '        case INDEX_op_neo98_check: {'
        text = replace_once(text, marker, marker + '\n            ++neo98_profile_entries;')
    elif source.name == 'translate-all.c':
        function = 'TranslationBlock *tb_gen_code(CPUState *cpu,'
        start = text.index(function)
        body = text.index('{', start)
        text = text[:start] + '''
#include <time.h>
extern void neo98_profile_block(uint64_t, unsigned, unsigned, unsigned,
                                uint64_t, uint64_t, uint64_t);
#define PROFILE_NOW() clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
''' + text[start:body + 1] + '''
    const uint64_t profile_start = PROFILE_NOW();
    uint64_t before, decode = 0, emit = 0;
''' + text[body + 1:]
        for marker, name in (
                ('    gen_intermediate_code(cpu, tb, max_insns);', 'decode'),
                ('    gen_code_size = tcg_gen_code(tcg_ctx, tb);', 'emit')):
            text = replace_once(text, marker, '    before = PROFILE_NOW();\n' + marker +
                                f'\n    {name} += PROFILE_NOW() - before;')
        marker = '    existing_tb = tb_link_page(cpu->uc, tb, phys_pc, phys_page2);'
        text = replace_once(text, marker, marker + '''
    neo98_profile_block(pc, tb->size, gen_code_size, tb->icount,
                        PROFILE_NOW() - profile_start, decode, emit);
''')
    else:
        raise ValueError(f'Unknown instrumentation source {source.name}')
    destination = directory / source.name
    write(destination, text)
    return destination


def compile_test(trace):
    subprocess.run([sys.executable, 'ios/build_core.py', 'macosx', '-j', '3',
                    *(['--profile-system'] if trace else [])], cwd=ROOT, check=True)
    binary = BUILD / 'tests' / ('benchmark_translation' if trace else 'benchmark_system')
    binary.parent.mkdir(parents=True, exist_ok=True)
    library = BUILD / 'macosx' / ('libNeo98System.a' if trace else 'libNeo98Core.a')
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-fobjc-arc', '-Wl,-dead_strip',
                    '-DNEO98_MOBILE', '-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE',
                    *(['-DNEO98_PROFILE_SYSTEM'] if trace else []), '-Iios/runtime', '-Isrc', '-Itools',
                    'ios/tests/benchmark_system.mm', library, '-lz', '-framework', 'CoreVideo',
                    '-framework', 'IOSurface', '-framework', 'ImageIO', '-framework', 'CoreGraphics',
                    '-framework', 'Metal', '-framework', 'Foundation', '-o', binary], cwd=ROOT, check=True)
    return binary


def measure(source, out, trace, repetitions):
    if repetitions < 1:
        raise ValueError('Use at least one repetition')
    if out == source or source in out.parents or out.exists():
        raise ValueError('Choose a new results directory outside the input drive')
    for path in ('WINDOWS/EXPLORER.EXE', 'WINDOWS/NOTEPAD.EXE', 'WINDOWS/CALC.EXE',
                 'Program Files/Accessories/MSPAINT.EXE', 'Program Files/Accessories/WORDPAD.EXE'):
        if not (source / path).is_file():
            raise ValueError(f'Missing required program {path} on the input drive')
    binary = compile_test(trace)
    out.mkdir(parents=True)
    env = dict(os.environ, NEO98_CPU='unicorn')
    runs = []
    for index in range(repetitions):
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            drive = Path(tmp) / 'C'
            shutil.copytree(source, drive)
            journal = source.with_name(source.name + '.registry')
            if journal.is_file():
                shutil.copyfile(journal, drive.with_suffix('.registry'))
            subprocess.run([binary, '--disposable-copy', drive], cwd=tmp, env=env, check=True, timeout=300)
            data = json.loads((Path(tmp) / 'profile.json').read_text())
            (out / f'run-{index + 1}.json').write_text(json.dumps(data, indent=2) + '\n')
            runs.append(data)
    summary = dict(physical_ipad=False, runtime='macOS mobile interpreter', trace=trace,
                   sha256=sha(binary), runs=repetitions, medians=[])
    for boot in (1, 2):
        values = [[row for row in run if row['boot'] == boot] for run in runs]
        result = dict(boot=boot,
                      desktop_ms=statistics.median(rows[0]['wall_ms'] + rows[1]['wall_ms'] for rows in values),
                      cpu_ms=statistics.median(sum(row['cpu_ms'] for row in rows) for rows in values))
        if trace:
            result['generate_ms'] = statistics.median(sum(row['generate_ms'] for row in rows) for rows in values)
        summary['medians'].append(result)
    (out / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(json.dumps(summary, indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--drive', type=Path, required=True, help='installed Win98 SE C directory')
    parser.add_argument('--out', type=Path, required=True, help='new output directory')
    parser.add_argument('--trace', action='store_true', help='measure bytecode generation with a separate instrumented library')
    parser.add_argument('--repeat', type=int, default=1, help='independent processes, each with two boots')
    args = parser.parse_args()
    os.umask(0o077)
    try:
        measure(args.drive.resolve(), args.out.resolve(), args.trace, args.repeat)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
