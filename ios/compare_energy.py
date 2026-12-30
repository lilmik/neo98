#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare adjacent baseline/new Neo98 energy result directories.

Machine validation uses matching model and runtime. If machine IDs are present,
they must also match. The physical device and system identity still need to be
confirmed during acquisition because result.json omits machine IDs.
"""
import json
import math
import statistics
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from ipad_browser import energy_summary


def load(path):
    with (Path(path) / 'result.json').open() as f:
        r = json.load(f)
    if not isinstance(r, dict):
        raise ValueError('result.json must contain an object')
    intervals = energy_summary(r)
    if r.get('prompt', False) or r.get('prompts', 0) or any(s.get('prompt', False) for s in r['samples']):
        raise ValueError('prompt detected')
    if not isinstance(r.get('desktop'), list) or len(r['desktop']) != 2:
        raise ValueError('missing desktop size')
    if r.get('checksum') != 58887 or r.get('scroll_y') != 768:
        raise ValueError('invalid local page checksum or scroll position')
    for key in ('boot_ms', 'title_ms', 'home_ms', 'home_cpu_ms', 'local_ms'):
        value = r.get(key)
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value <= 0:
            raise ValueError('invalid positive timing ' + key)
    samples = r['samples']
    if any(s.get('thermal', 9) >= 2 or s.get('low_power') is not False for s in samples):
        raise ValueError('hot or low-power sample')
    if not r.get('model') or not r.get('runtime'):
        raise ValueError('missing model or runtime identity')
    if any('power' not in s for s in samples):
        raise ValueError('missing power mode')
    powers = {s.get('power') for s in samples}
    if len(powers) != 1:
        raise ValueError('missing or changing power mode')
    begin = next(s for s in samples if s.get('marker') == 'idle_begin')
    end = next(s for s in samples if s.get('marker') == 'idle_end')
    target = begin['at_ms'] + 2000
    tick = next((s for s in samples if s.get('marker') == 'tick' and target <= s['at_ms'] < end['at_ms']), None)
    steady = None
    if tick is not None and end['at_ms'] - tick['at_ms'] >= 2000:
        steady = (end['cpu_ms'] - tick['cpu_ms']) * 100 / (end['at_ms'] - tick['at_ms'])
    return r, intervals, next(iter(powers)), steady


def change_pct(before, after):
    return None if before is None or before == 0 else (before - after) * 100 / abs(before)


def metrics(r, intervals, steady):
    result = {
        'boot_ms': r['boot_ms'], 'startup_us.registry': r['startup_us']['registry'],
        'startup_us.replay': r['startup_us']['replay'], 'home_ms': r['home_ms'],
        'home_cpu_ms': r['home_cpu_ms'], 'local_ms': r.get('local_ms'),
        **{k + '.cpu_pct': intervals[k]['cpu_pct'] for k in ('idle', 'pointer', 'browser')},
        **{k + '.pumps': intervals[k]['pumps'] for k in ('idle', 'pointer', 'browser')},
        'pointer.frames': intervals['pointer']['frames'],
    }
    if steady is not None:
        result['idle.steady_cpu_pct'] = steady
    return result


def main(paths):
    if not paths or len(paths) % 2:
        raise ValueError('provide BASE NEW directory pairs')
    pairs = []
    ids = set()
    for i in range(0, len(paths), 2):
        base, bi, bp, bs = load(paths[i]); new, ni, np, ns = load(paths[i + 1])
        for r in (base, new):
            rid = r.get('run')
            if not rid or rid in ids:
                raise ValueError('missing or duplicate run')
            ids.add(rid)
        if (base['model'], base['runtime'], base['desktop'], bp, base.get('checksum')) != (new['model'], new['runtime'], new['desktop'], np, new.get('checksum')):
            raise ValueError('pair model, runtime, desktop, power mode or local checksum differs')
        if (base.get('machine') is None) != (new.get('machine') is None):
            raise ValueError('pair machine identity is incomplete')
        if base.get('machine') is not None and base['machine'] != new['machine']:
            raise ValueError('pair machine differs')
        if base.get('checksum') is None or not base.get('local_ms', 0) > 0:
            raise ValueError('missing local page load result')
        identity = (base.get('machine'), base['model'], base['runtime'], base['desktop'], bp, base.get('checksum'))
        if pairs and identity != pairs[0][4]:
            raise ValueError('all runs must use the same machine profile, desktop, power mode and checksum')
        bm, nm = metrics(base, bi, bs), metrics(new, ni, ns)
        keys = bm.keys() & nm.keys()
        bm, nm = {k: bm[k] for k in keys}, {k: nm[k] for k in keys}
        changes = {key: change_pct(b, nm[key]) for key, b in bm.items()}
        pairs.append((bm, nm, changes, base['samples'] + new['samples'], identity))
    keys = set.intersection(*(set(p[0]) for p in pairs))
    for b, n, c, samples, identity in pairs:
        bkeys = set(b) & keys
        nkeys = set(n) & keys
        common = bkeys & nkeys
        filtered = ({k: b[k] for k in common}, {k: n[k] for k in common},
                    {k: c[k] for k in common})
        b.clear(); b.update(filtered[0])
        n.clear(); n.update(filtered[1])
        c.clear(); c.update(filtered[2])
    output = {'pairs': [], 'median': {'baseline': {}, 'new': {}, 'change_pct': {}}, 'thermal': {}, 'battery_range': None}
    for ix, (b, n, c, samples, _) in enumerate(pairs, 1):
        output['pairs'].append({'pair': ix, 'baseline': b, 'new': n, 'change_pct': c})
    for key in keys:
        output['median']['baseline'][key] = statistics.median([p[0][key] for p in pairs])
        output['median']['new'][key] = statistics.median([p[1][key] for p in pairs])
        vals = [p[2][key] for p in pairs if p[2][key] is not None]
        output['median']['change_pct'][key] = statistics.median(vals) if vals else None
    thermals = [s['thermal'] for p in pairs for s in p[3]]
    batteries = [s['battery'] for p in pairs for s in p[3] if 'battery' in s]
    output['thermal'] = {str(t): thermals.count(t) for t in sorted(set(thermals))}
    output['battery_range'] = [min(batteries), max(batteries)] if batteries else None
    print(json.dumps(output, allow_nan=False, indent=2))


if __name__ == '__main__':
    try:
        main(sys.argv[1:])
    except (OSError, ValueError, KeyError, TypeError, json.JSONDecodeError) as e:
        print(json.dumps({'error': str(e)}), file=sys.stderr)
        raise SystemExit(2)
