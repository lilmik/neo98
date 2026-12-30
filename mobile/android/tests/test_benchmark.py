# SPDX-License-Identifier: GPL-2.0-or-later
from contextlib import redirect_stdout
from io import StringIO
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ANDROID = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ANDROID))
sys.path.insert(0, str(ANDROID / 'tests'))
import benchmark
from run_cpu_checks import cases_for


def trace_row(engine='fex'):
    phase = dict(step_us=100, display_us=200, notify_us=50, idle_us=100,
                 lock_us=10, fill_us=20, post_us=30, wall_us=700,
                 frames=1, retries=0, displays=2, compiles=1 if engine == 'fex' else 0)
    post = {**phase, 'wall_us': 1000, 'compiles': 0}
    return dict(boot_trace=dict(setup_us=100, start_us=200,
                                pre_shell=phase, post_shell=post),
                shell_ms=1, boot_ms=2, engine=engine)


class BenchmarkTests(unittest.TestCase):
    def test_valid_trace_and_rejections(self):
        for engine in ('fex', 'unicorn'):
            row = trace_row(engine)
            benchmark.verify_boot_trace(row)
            bad = {**row, 'boot_ms': 4}
            with self.assertRaises(RuntimeError):
                benchmark.verify_boot_trace(bad)
            bad = trace_row(engine)
            bad['engine'] = 'unicorn' if engine == 'fex' else 'fex'
            with self.assertRaises(RuntimeError):
                benchmark.verify_boot_trace(bad)

    def test_tablet_accepts_only_matching_project_avds(self):
        for pages, avd in ((4096, 'Neo98Tablet'), (16384, 'Neo98Tablet16K')):
            answers = (avd, 'arm64-v8a', 'Physical size: 2560x1600', 'lock 0', str(pages))
            with patch.object(benchmark.Tablet, 'run', side_effect=answers) as run:
                tablet = benchmark.Tablet('emulator-5554', pages)
            self.assertEqual(tablet.pages, pages)
            self.assertEqual(run.call_count, 5)
        with patch.object(benchmark.Tablet, 'run', side_effect=AssertionError), self.assertRaises(ValueError):
            benchmark.Tablet('device-123', 4096)
        with patch.object(benchmark.Tablet, 'run', return_value='Neo98Tablet16K'):
            with self.assertRaises(ValueError):
                benchmark.Tablet('emulator-5554', 4096)
        answers = ('Neo98Tablet', 'arm64-v8a', 'Physical size: 2560x1600', 'lock 0', '16384')
        with patch.object(benchmark.Tablet, 'run', side_effect=answers):
            with self.assertRaises(ValueError):
                benchmark.Tablet('emulator-5554', 4096)

    def test_reject_inconsistent_phase_counters(self):
        for change in ({'notify_us': 400}, {'post_us': 190}, {'retries': 2}, {'idle_us': -1}):
            with self.subTest(change=change):
                row = trace_row()
                row['boot_trace']['pre_shell'].update(change)
                with self.assertRaises(RuntimeError):
                    benchmark.verify_boot_trace(row)

    def test_cpu_case_page_combinations(self):
        fast = list(cases_for('image-data', 4096))
        large = list(cases_for('image-data', 16384))
        self.assertEqual(fast, [((), ('0', '0'), 'CPU CHECK engine=fex page=4096')])
        self.assertEqual([case for _, case, _ in large],
                         [(str(mode), dual) for mode in (*range(7), *range(10, 18))
                          for dual in ('0', '1')])
        self.assertTrue(all(marker == 'CPU CHECK engine=fex page=16384'
                            for _, _, marker in large))

    def test_total_uses_matched_runs(self):
        def sample(boot, home):
            return dict(status='ok', boot_ms=boot, home_ms=home, page_ms=100,
                        boot_cpu_ms=200, home_cpu_ms=200, page_cpu_ms=200,
                        js_ms=10, layout_ms=10, scroll_ms=10)

        pairs = [dict(reuse=sample(boot, home), fex=sample(100, 100))
                 for boot, home in ((100, 900), (900, 100), (100, 100))]
        output = StringIO()
        with redirect_stdout(output):
            benchmark.summarize(pairs)
        total = next(s for s in output.getvalue().splitlines() if s.startswith('timed_total_ms:'))
        self.assertIn('1100.0 -> 300.0 ms', total)
        self.assertIn('2/3', total)


if __name__ == '__main__':
    unittest.main()
