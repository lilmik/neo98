# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline tests for paired energy comparisons."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import compare_energy  # noqa: E402


def fixture(run, scale=1):
    samples = []
    for i, stage in enumerate(('idle', 'pointer', 'home', 'browser')):
        offset = i * 7000
        start = dict(marker=stage + '_begin', at_ms=offset, cpu_ms=offset, frames=offset, pumps=offset,
                     sleeps=0, audio=0, shared=0, resident=0, copies=0, unchanged=0,
                     engine_us=0, display_us=0, display_wait_us=0, thermal=i % 2,
                     battery=80-i, brightness=0.5, power=1, low_power=False)
        for key in ('sleeps', 'audio', 'shared', 'resident', 'copies', 'unchanged',
                    'engine_us', 'display_us', 'display_wait_us'):
            start[key] = offset
        end = dict(start, marker=stage + '_end', at_ms=offset + 100, cpu_ms=offset + 20 * scale,
                   frames=offset + 10, pumps=offset + 4 * scale, sleeps=offset + 1,
                   audio=offset, shared=offset + 1, resident=offset + 1, copies=offset + 1,
                   unchanged=offset + 1, engine_us=offset + 1, display_us=offset + 1,
                   display_wait_us=offset + 1)
        if stage == 'idle':
            end['at_ms'] = offset + 6100
            end['cpu_ms'] = offset + 20 * scale + 40 * scale
            samples.extend((start, dict(start, marker='tick', at_ms=offset + 2100,
                                        cpu_ms=offset + 20 * scale, thermal=0), end))
        else:
            samples.extend((start, end))
    return dict(run=run, model='iPad', runtime='testOS', desktop=[820, 615],
                checksum=58887, scroll_y=768, local_ms=200 * scale, boot_ms=35 * scale, title_ms=50 * scale,
                home_ms=100 * scale, home_cpu_ms=60 * scale,
                startup_us=dict(mount=1, fonts=2, registry=8, replay=7, setup=3,
                                video=4, start=5), samples=samples)


class CompareEnergyTest(unittest.TestCase):
    def run_compare(self, values):
        with tempfile.TemporaryDirectory() as d:
            paths = []
            for i, value in enumerate(values):
                p = Path(d) / str(i)
                p.mkdir()
                (p / 'result.json').write_text(json.dumps(value))
                paths.append(str(p))
            return compare_energy.main(paths)

    def test_pair_medians_and_output_privacy(self):
        a, b = fixture('RUN-BASE-SECRET'), fixture('RUN-NEW-SECRET', 0.5)
        with tempfile.TemporaryDirectory() as d:
            paths = []
            for i, value in enumerate((a, b)):
                p = Path(d) / str(i); p.mkdir()
                (p / 'result.json').write_text(json.dumps(value)); paths.append(str(p))
            from unittest.mock import patch
            with patch('builtins.print') as out:
                compare_energy.main(paths)
            data = json.loads(out.call_args.args[0])
        self.assertEqual(data['median']['change_pct']['boot_ms'], 50)
        self.assertEqual(data['pairs'][0]['baseline']['boot_ms'], 35)
        self.assertEqual(data['median']['change_pct']['home_ms'], 50)
        self.assertEqual(data['median']['change_pct']['pointer.pumps'], 50)
        self.assertEqual(data['pairs'][0]['baseline']['idle.steady_cpu_pct'], 1.0)
        self.assertEqual(data['pairs'][0]['new']['idle.steady_cpu_pct'], 0.5)
        self.assertEqual(data['thermal'], {'0': 10, '1': 8})
        text = json.dumps(data)
        for secret in ('RUN-BASE-SECRET', 'RUN-NEW-SECRET', d):
            self.assertNotIn(secret, text)

    def test_rejects_empty_duplicate_incompatible_and_safe_zero(self):
        with self.assertRaises(ValueError):
            compare_energy.main([])
        with self.assertRaises(ValueError):
            self.run_compare([fixture('same'), fixture('same')])
        bad = fixture('b'); bad['desktop'] = [1024, 768]
        with self.assertRaises(ValueError):
            self.run_compare([fixture('a'), bad])
        bad = fixture('b'); bad['checksum'] = 58886
        with self.assertRaises(ValueError):
            self.run_compare([fixture('a'), bad])
        bad = fixture('b'); bad['scroll_y'] = 767
        with self.assertRaises(ValueError):
            self.run_compare([fixture('a'), bad])

    def test_steady_metric_omitted_without_tick_or_two_seconds(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d); (path / 'result.json').write_text(json.dumps(fixture('old')))
            r = fixture('old')
            r['samples'] = [s for s in r['samples'] if s.get('marker') != 'tick']
            (path / 'result.json').write_text(json.dumps(r))
            self.assertIsNone(compare_energy.load(path)[3])
            r = fixture('short')
            r['samples'] = [s for s in r['samples'] if s.get('marker') != 'tick']
            begin = next(s for s in r['samples'] if s.get('marker') == 'idle_begin')
            end = next(s for s in r['samples'] if s.get('marker') == 'idle_end')
            r['samples'].insert(r['samples'].index(end), dict(begin, marker='tick', at_ms=begin['at_ms'] + 2000, cpu_ms=begin['cpu_ms']))
            end['at_ms'] = begin['at_ms'] + 3999
            (path / 'result.json').write_text(json.dumps(r))
            self.assertIsNone(compare_energy.load(path)[3])

    def test_percentage_zero_denominator(self):
        self.assertIsNone(compare_energy.change_pct(0, 1))


if __name__ == '__main__':
    unittest.main()
