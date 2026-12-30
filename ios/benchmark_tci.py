#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Quick, paired CPU comparisons on the macOS build of the ARM64 mobile core."""
import argparse
import json
import os
from pathlib import Path
import shutil
import shlex
import statistics
import subprocess
import sys
import tempfile

from tci_checks import verify
from tci_variants import ARM_VARIANTS, FUSED_LENGTHS, PATH_VARIANTS, TUNED_VARIANTS, VARIANTS

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BUILD = ROOT / 'build' / 'ios'
LAB = BUILD / 'tci-lab'
BASE = BUILD / 'macosx'
CORE = BASE / 'libNeo98Core.a'
ORIGINAL = ('branch', 'memory', 'alu', 'pixels', 'x87')
STRINGS = ('movsb', 'movsd', 'stosb', 'stosd')
JUMPS = ('call_ret', 'indirect')
CASES = ORIGINAL + STRINGS + JUMPS + ('subtract', 'imports')
HOT = ('paths-hot', 'tuned-hot')


def write(path, contents):
    if not path.is_file() or path.read_text() != contents:
        path.write_text(contents)


def escape(path):
    return str(path).replace('$', '$$').replace(' ', '$ ').replace(':', '$:')


def build(profile=False, system=False, variants=VARIANTS):
    LAB.mkdir(parents=True, exist_ok=True)
    libraries = {}
    diagnostics = ('paths-profile',) if variants == PATH_VARIANTS else ('profile', 'fusion-profile')
    if variants == TUNED_VARIANTS:
        diagnostics = HOT
    for name in (*variants, *(diagnostics if profile else ())):
        libraries[name] = CORE if name == 'tci' else BASE / 'tci-lab' / f'libNeo98-{name}.a'
    ninja = [
        'rule compile',
        '  command = $cc $flags -MMD -MF $out.d -c $in -o $out',
        '  depfile = $out.d', '  deps = gcc',
        'rule link',
        '  command = /usr/bin/clang++ -Wl,-dead_strip $in -lz -framework Foundation -framework Metal $extra -o $out',
    ]

    for test in (['quick', 'system'] if system else ['quick']):
        source = 'benchmark_tci_quick.cpp' if test == 'quick' else 'benchmark_system.mm'
        flags = ['-std=c++17', '-O2']
        flags += ['-I' + str(ROOT / i) for i in ('src', 'tools', 'ios/runtime')]
        if test == 'system':
            flags += ['-fobjc-arc', '-DNEO98_MOBILE', '-DNEO98_RUNTIME_CONTENT', '-DNEO98_NO_REGISTRY_IMAGE']
        ninja.extend([f'build {test}.o: compile {escape(HERE / "tests" / source)}',
                      '  cc = /usr/bin/clang++', '  flags = ' + shlex.join(flags).replace('$', '$$')])
        for name, library in libraries.items():
            if test == 'system' and name == 'fusion-profile':
                continue
            ninja.append(f'build {test}-{name}: link {test}.o {escape(library)}')
            if test == 'system':
                ninja.append('  extra = -framework CoreVideo -framework IOSurface -framework ImageIO -framework CoreGraphics')
    write(LAB / 'build.ninja', '\n'.join(ninja) + '\n')
    subprocess.run(['ninja', '-j', '4', '--quiet'], cwd=LAB, check=True)
    return {name: libraries[name] for name in variants}


def validate_drive(source):
    source = source.resolve()
    if (source in LAB.parents or source == LAB or LAB in source.parents or
            not (source / 'WINDOWS/EXPLORER.EXE').is_file()):
        raise ValueError('Expected an installed Win98 C directory outside the output tree')
    return source


def copy_drive(source, tmp):
    # APFS clones are copy-on-write. Dereference links so guest writes
    # through a link in the disposable drive cannot modify the original.
    drive = Path(tmp) / 'C'
    if subprocess.run(['/bin/cp', '-cRL', source, drive]).returncode:
        drive = Path(tmp) / 'fallback' / 'C'
        shutil.copytree(source, drive)
    journal = source.with_name(source.name + '.registry')
    if journal.is_file():
        shutil.copyfile(journal, drive.with_suffix('.registry'))
    return drive


def desktop(source, profile, variants=VARIANTS, prefix=''):
    """Optional end-to-end check, outside the timed microbenchmarks."""
    source = validate_drive(source)
    sessions = {}
    diagnostics = ('paths-profile',) if variants == PATH_VARIANTS else ('profile',)
    if variants == TUNED_VARIANTS:
        diagnostics = HOT
    for name in (*variants, *(diagnostics if profile else ())):
        with tempfile.TemporaryDirectory(dir=LAB) as tmp:
            drive = copy_drive(source, tmp)
            env = dict(os.environ, NEO98_TCI_PROFILE=str(Path(tmp) / 'counts.json'))
            subprocess.run([LAB / f'system-{name}', '--disposable-copy', drive],
                           env=env, cwd=tmp, check=True, timeout=300)
            rows = json.loads((Path(tmp) / 'profile.json').read_text())
            if name in diagnostics:
                filename = name + '-system.json' if name in HOT else prefix + 'system-profile.json'
                show_profile(Path(tmp) / 'counts.json', filename)
                continue
            sessions[name] = rows
            for boot in (1, 2):
                stages = [r for r in rows if r['boot'] == boot]
                cpu = sum(r['cpu_ms'] for r in stages)
                mount, ready = (r['wall_ms'] for r in stages[:2])
                print(f'{name} boot {boot}: mount {mount:.1f} ms, desktop after mount {ready:.1f} ms, '
                      f'CPU {cpu:.1f} ms', flush=True)
        write(LAB / f'{prefix}system.json', json.dumps(sessions, indent=2) + '\n')


def show_profile(path, output):
    counts = json.loads(path.read_text())
    write(LAB / output, json.dumps(counts, indent=2) + '\n')
    if 'ram' in counts:
        if counts['ops'].get('unknown') or not counts['total']:
            raise ValueError('Unidentified threaded handler')
        hits = sum(row['hit'] for row in counts['ram'])
        accesses = hits + sum(row['slow'] for row in counts['ram'])
        if not 0 < hits <= accesses or not 0 <= counts['predecoded'] <= hits:
            raise ValueError('Inconsistent RAM hit counts')
        fused = ('restore', 'load32', 'save64', 'decrement', 'difference')
        if output.startswith('tuned-hot') and (not counts['predecoded'] or
                not all(counts['ops'].get('hot_' + op) for op in fused)):
            raise ValueError('Missing predecoded RAM accesses or fused handlers')
        print(f"{output}: {counts['total']:,} handler entries, RAM {hits:,}/{accesses:,}, "
              f"predecoded {counts['predecoded']:,}")
        for op, n in sorted(counts['pairs'].items(), key=lambda item: -item[1])[:8]:
            print(f'  {n:>12,}  {op}')
        return counts
    if 'lookups' in counts:
        if not 0 < counts['chained'] <= counts['lookups'] or not counts['skipped_blocks']:
            raise ValueError('REP or indirect chaining was not exercised')
        print(f"{output}: {counts['chained']:,}/{counts['lookups']:,} chained, "
              f"{counts['skipped_blocks']:,} skipped block entries, "
              f"{counts['copied_bytes']:,} bytes copied and {counts['filled_bytes']:,} bytes filled")
        return counts
    print(f"{output}: {counts['total']:,} operations, {counts['direct']:,} predicted jumps,"
          f" {counts['missing_triples']} missed triples")
    for group in ('ops', 'pairs', 'triples'):
        for op, hits in sorted(counts[group].items(), key=lambda row: -row[1])[:3]:
            print(f'  {hits:>12,}  {op}')
    return counts


def measure_fusion():
    with tempfile.TemporaryDirectory(dir=LAB) as tmp:
        path = Path(tmp) / 'counts.json'
        profiled = benchmark('profile', 1, path)
        before = show_profile(path, 'profile.json')
        path = Path(tmp) / 'fused.json'
        check(benchmark('fusion-profile', 1, path), profiled)
        after = json.loads(path.read_text())
        write(LAB / 'fusion-profile.json', json.dumps(after, indent=2) + '\n')
        hits = {op: after['ops'].get(op, 0) for op in FUSED_LENGTHS}
        saved = sum(hits[op] * (length - 1) for op, length in FUSED_LENGTHS.items())
        if not saved or before['total'] != after['total'] + saved:
            raise ValueError('Fused operation accounting mismatch')
        original_dispatch = before['total'] - before['direct']
        fused_dispatch = after['total'] - after['direct']
        print(f"Fused handlers {hits}, {saved / before['total']:.1%} fewer operations, "
              f"{1 - fused_dispatch / original_dispatch:.1%} fewer switch entries")
        return profiled


def benchmark(name, scale, profile=None):
    env = os.environ.copy()
    if profile:
        env['NEO98_TCI_PROFILE'] = str(profile)
    lines = subprocess.check_output([LAB / f'quick-{name}', str(scale)], cwd=LAB,
                                    env=env, text=True, timeout=120)
    rows = [json.loads(line) for line in lines.splitlines()]
    if tuple(row['name'] for row in rows) != CASES or any(
            r['cpu_ns'] <= 0 or r['wall_ns'] <= 0 for r in rows):
        raise ValueError(f'Invalid timing data for {name}')
    return {row.pop('name'): row for row in rows}


def check(rows, baseline, reference='tci'):
    for case in CASES:
        for key in ('checksum', 'iterations'):
            if rows[case][key] != baseline[case][key]:
                raise ValueError(f'{case} {key} differs from {reference}')


def summary(rounds, variants=VARIANTS):
    # Compute ratios within each round so transient clock changes affect
    # paired comparisons less. Give each workload equal weight.
    result = {}
    if len(rounds) == 1:
        print('Smoke check only. Use 4 or more paired rounds for performance comparisons.')
    reference = variants[0]
    label = 'TCI' if reference == 'tci' else reference
    width = max(8, len(label) + 3)
    print(f'CPU throughput vs {label} (paired medians, positive = faster)')
    print(f'{"workload":12} {label + "/ms":>{width}}' + ''.join(f' {name:>10}' for name in variants[1:]))
    groups = {'geomean': ORIGINAL, 'rep-mean': STRINGS, 'jump-mean': JUMPS}
    for case in (*CASES, *groups):
        row = {}
        baseline = statistics.median(r[reference][case]['cpu_ns'] for r in rounds) / 1e6 if case in CASES else None
        line = f'{case:12} ' + (f'{baseline:{width}.2f}' if baseline else ' ' * width)
        for name in variants[1:]:
            ratios = [statistics.geometric_mean(
                r[reference][k]['cpu_ns'] / r[name][k]['cpu_ns']
                for k in groups.get(case, [case])) for r in rounds]
            median = statistics.median(ratios)
            row[name] = dict(ratio=median, low=min(ratios), high=max(ratios),
                             mad=statistics.median(abs(x - median) for x in ratios))
            line += f' {median:9.2f}x' if median >= 3 else f' {median - 1:+10.1%}'
        result[case] = row
        print(line)
    return result


def main(args):
    os.umask(0o077)
    os.environ['NEO98_CPU'] = 'unicorn'
    if args.quick:
        args.rounds = 1
        args.verify = True
    if not 1 <= args.rounds <= 100 or not 1 <= args.scale <= 100:
        raise ValueError('rounds and scale must be between 1 and 100')
    if args.reuse:
        variants, prefix, target = ('tuned', 'reuse'), 'reuse-', '--tci-tuned'
    elif args.compact:
        variants, prefix, target = ('tuned', 'compact'), 'compact-', '--tci-tuned'
    elif args.tuned:
        variants, prefix, target = TUNED_VARIANTS, 'tuned-', '--tci-tuned'
    elif args.paths:
        variants, prefix, target = PATH_VARIANTS, 'paths-', '--tci-paths'
    elif args.arm64:
        variants, prefix, target = ARM_VARIANTS, 'arm64-', '--tci-arm64'
    else:
        variants, prefix, target = VARIANTS, '', '--tci-lab'
    subprocess.run([sys.executable, HERE / 'build_core.py', 'macosx', target], cwd=ROOT, check=True)
    libraries = build(args.profile, bool(args.drive), variants)
    tests = verify(LAB, libraries) if args.verify else []
    if tests:
        print(f'{len(tests)} CPU checks passed on all {len(libraries)} variants')
    if args.profile and args.tuned:
        with tempfile.TemporaryDirectory(dir=LAB) as tmp:
            for name in HOT:
                path = Path(tmp) / (name + '.json')
                rows = benchmark(name, 1, path)
                show_profile(path, name + '.json')
                if name == HOT[0]:
                    profiled = rows
                else:
                    check(rows, profiled, HOT[0])
    elif args.profile and args.paths:
        with tempfile.TemporaryDirectory(dir=LAB) as tmp:
            path = Path(tmp) / 'counts.json'
            profiled = benchmark('paths-profile', 1, path)
            show_profile(path, 'paths-profile.json')
    elif args.profile:
        profiled = measure_fusion()
    # A balanced Latin square rotates each variant through every position
    # and each ordered pair through adjacent positions in four rounds.
    rounds = []
    for i in range(args.rounds):
        if len(variants) == 2:
            order = variants[::-1] if i % 2 else variants
        else:
            order = [variants[(i + j) % 4] for j in (0, 1, 3, 2)]
        runs = {name: benchmark(name, args.scale) for name in order}
        for name in runs:
            check(runs[name], runs[variants[0]], variants[0])
        rounds.append(runs)
    if args.profile:
        ref = variants[0]
        check(profiled, rounds[0][ref] if args.scale == 1 else benchmark(ref, 1), ref)
    results = dict(rounds=rounds, scale=args.scale, checks=tests, summary=summary(rounds, variants))
    report = LAB / (prefix + ('smoke.json' if args.quick else 'results.json'))
    write(report, json.dumps(results, indent=2) + '\n')
    print(report, flush=True)
    if args.drive:
        desktop(args.drive, args.profile, variants, prefix)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    mode = p.add_mutually_exclusive_group()
    mode.add_argument('--quick', action='store_true', help='one smoke round and all CPU checks')
    mode.add_argument('--rounds', type=int, default=4, help='use 1 for smoke testing, multiples of 4 for comparisons')
    p.add_argument('--scale', type=int, default=1, help='multiply loop iterations (1..100)')
    experiment = p.add_mutually_exclusive_group()
    experiment.add_argument('--profile', action='store_true', help='separate diagnostic run, always at scale 1')
    experiment.add_argument('--arm64', action='store_true', help='compare ARM64 dispatch and register caching against combined')
    generation = p.add_mutually_exclusive_group()
    generation.add_argument('--paths', action='store_true', help='compare REP and indirect chaining against asm-regs')
    generation.add_argument('--tuned', action='store_true', help='compare memory and handler fusion against PATHS')
    generation.add_argument('--reuse', action='store_true', help='compare smaller block entries against TUNED')
    generation.add_argument('--compact', action='store_true', help='compare compact bytecode storage against TUNED')
    p.add_argument('--verify', action='store_true', help='also run the short CPU correctness tests')
    p.add_argument('--drive', type=Path, help='also exercise Win98 desktop and accessories on temporary copies')
    try:
        args = p.parse_args()
        if args.arm64 and (args.paths or args.tuned or args.compact or args.reuse):
            p.error('choose only one of --arm64, --paths, --tuned, --compact and --reuse')
        if (args.compact or args.reuse) and args.profile:
            p.error('--compact and --reuse require uninstrumented cores')
        main(args)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        p.error(str(error))
