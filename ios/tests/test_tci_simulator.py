# SPDX-License-Identifier: GPL-2.0-or-later
"""Synthetic RetroZilla trials. No Xcode, simulator or Win98 installation needed."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import benchmark_tci_simulator as bench


def report(run, ms=100):
    return dict(run=run, status='ok', desktop=[820, 615], prompt=False, checksum=58887,
                scroll_y=768, **{k: ms for k in bench.TIMINGS})


class BrowserResults(unittest.TestCase):
    def test_reject_incomplete_browser_work(self):
        run = str(uuid.uuid4())
        for change in (dict(status='timeout'), dict(run=str(uuid.uuid4())),
                       dict(checksum=58886), dict(scroll_y=0), dict(prompt=1),
                       dict(desktop=[0, 615]), dict(home_ms=float('nan')),
                       dict(js_ms=0), dict(layout_ms=0), dict(work_cpu_ms=-1)):
            with self.subTest(change=change):
                self.assertRaises(ValueError, bench.metrics, dict(report(run), **change), run)
        self.assertRaises(ValueError, bench.metrics, report('bad'), 'bad')

    def test_paired_medians(self):
        pairs = [dict(paths=report('a', a), tuned=report('b', b))
                 for a, b in [(100, 90), (200, 100), (400, 300)]]
        summary = bench.summarize(pairs)['home_ms']
        self.assertEqual(summary['paths_ms'], 200)
        self.assertEqual(summary['tuned_ms'], 100)
        self.assertEqual(summary['time_saved_pct'], 25)

    def test_abba_and_reanalysis(self):
        udid = str(uuid.uuid4()).upper()
        installs = []

        def simulated(*args, env=None):
            if args[0] == 'list':
                device = dict(udid=udid, deviceTypeIdentifier='iPad', state='Booted')
                return json.dumps(dict(devices={'fixture': [device]}))
            if args[0] == 'install':
                installs.append(args[2].name)
                return
            self.assertEqual(args[0], 'launch')
            self.assertIn('--test-browser-bench', args)
            self.assertIn('--test-copy', args)
            self.assertEqual(env['SIMCTL_CHILD_NEO98_NET_OFFLINE'], '1')
            run = env['SIMCTL_CHILD_NEO98_TEST_RUN']
            bench.write(tmp / f'{run}-browser.json', report(run))
            (tmp / f'{run}-browser.png').write_bytes(b'fixture')
            (tmp / f'{run}-home.png').write_bytes(b'home')

        with tempfile.TemporaryDirectory() as root:
            tmp = Path(root)
            out = tmp / 'trials'
            args = SimpleNamespace(udid=udid, paths=tmp / 'paths', prior=None, tuned=tmp / 'tuned',
                                   first='paths', rounds=2, out=out)
            with patch.object(bench, 'sim', simulated), patch.object(bench, 'identify', side_effect=lambda app, v: app.name), \
                    patch.object(bench, 'temporary_folder', return_value=tmp), patch('builtins.print'):
                bench.benchmark(args)
                self.assertEqual(installs, ['paths', 'tuned', 'paths'])
                self.assertTrue((out / 'r2-tuned.png').exists())
                path = out / 'r1-tuned.json'
                data = json.loads(path.read_text())
                for change in (dict(desktop=[1180, 820]), dict(prompt=True)):
                    bench.write(path, dict(data, **change))
                    self.assertRaises(ValueError, bench.analyze, out)
                    result = json.loads((out / 'summary.json').read_text())
                    self.assertIn('r1-tuned', result['errors'])
                    self.assertEqual([p['round'] for p in result['pairs']], [2])
                args.out = tmp / 'compare'
                args.prior, args.first = args.tuned, None
                self.assertRaisesRegex(ValueError, 'identical', bench.benchmark, args)
                args.prior = tmp / 'prior'
                installs.clear()
                bench.benchmark(args)
                self.assertEqual(installs, ['prior', 'tuned', 'prior'])
                result = json.loads((args.out / 'summary.json').read_text())
                self.assertEqual(result['summary']['home_ms']['prior_ms'], 100)
                self.assertNotIn('paths_ms', result['summary']['home_ms'])


if __name__ == '__main__':
    unittest.main()
