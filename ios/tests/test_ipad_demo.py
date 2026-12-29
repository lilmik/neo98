# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline checks for the Direct3D demo counters and transfer guard."""
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ipad_demo import BRIDGE_COUNTERS, collect, delivery_metrics, metrics  # noqa: E402

HEADER = ('seconds,presents,engine_us,draw_us,wait_us,display_us,gpu_us,submitted,tnl_primitives,dxt,'
          'shared,resident,copies,timed,completed,errors\n')
SAMPLES = (HEADER + '0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n'
           '2,10,12000,12,0,500,10,100,20000,9,2,5,1,1,1,0\n'
           '4,110,212000,92,1,600,50010,300,220000,109,2,105,1,98,99,0\n'
           '6,210,412000,172,2,700,100010,500,420000,209,2,205,1,198,199,0\n').encode()


class DemoChecks(unittest.TestCase):
    def test_frame_timing_excludes_startup_and_retains_long_gaps(self):
        # One late handoff after warmup. Do not smooth it out of the report.
        ticks = [i / 60 + (0.1 if i >= 480 else 0) for i in range(601)]
        data = json.dumps(dict(run='demo', uncapped=False, seconds=ticks))
        summary = delivery_metrics(data, 'demo', False)
        self.assertAlmostEqual(summary['delivery_seconds'], 5.1)
        self.assertAlmostEqual(summary['deliveries_per_second'], 300 / 5.1)
        self.assertAlmostEqual(summary['gap_ms_p95'], 1000 / 60)
        self.assertAlmostEqual(summary['gap_ms_max'], 100 + 1000 / 60)
        self.assertEqual(summary['gaps_over_50ms'], 1)
        for run, uncapped in [('other', False), ('demo', True)]:
            with self.assertRaises(ValueError):
                delivery_metrics(data, run, uncapped)

    def test_invalid_delivery_reports(self):
        for times in ([], [0, 4, 6], [0, 5, 8, 8, 9], [0, 5, 7, 6, 10], [0, 5, float('nan'), 10]):
            with self.assertRaises(ValueError):
                delivery_metrics(json.dumps(dict(run='demo', uncapped=True, seconds=times)), 'demo', True)

    def test_first_rendered_interval_is_warmup(self):
        result = metrics(SAMPLES)
        self.assertEqual(result['presents_per_second'], 50)
        self.assertEqual(result['engine_us_per_present'], 2000)
        self.assertEqual(result['gpu_us_per_present'], 500)
        self.assertEqual(result['tnl_primitives_per_present'], 2000)
        self.assertEqual(result['copies'], 0)
        self.assertEqual(result['resident'], 200)
        self.assertEqual(result['submitted_per_present'], 2)
        self.assertNotIn('bindings_skipped_ratio', result)

    def test_metal_counters(self):
        lines = SAMPLES.decode().splitlines()
        lines[0] += ',' + ','.join(BRIDGE_COUNTERS)
        for i in range(1, len(lines)):
            counters = [200, 50, 5, 1024, 512, 2, 5, 9, 3, 4, 50, 0]
            lines[i] += ',' + ','.join(str(i * x) for x in counters)
        data = ('\n'.join(lines) + '\n').encode()
        result = metrics(data)
        self.assertEqual(result['bindings_skipped_ratio'], 0.75)
        self.assertEqual(result['uniform_bytes_skipped_ratio'], 0.5)
        self.assertEqual(result['display_wait_us_per_present'], 0.5)
        self.assertEqual(result['source_matches_per_present'], 0.09)
        with self.assertRaises(ValueError):
            metrics(data.replace(b',800,200,20,', b',800,2000,20,'))
        with self.assertRaises(ValueError):
            metrics(data.replace(b'bind_requests,', b'unknown,'))

    def test_invalid_logs(self):
        for data in (SAMPLES[:-6], SAMPLES.replace(b'6,210', b'6,11'),
                     SAMPLES.replace(b'6,210', b'nan,210'), SAMPLES.split(b'4,110')[0]):
            with self.assertRaises(ValueError):
                metrics(data)

    def test_reject_wrong_drive_before_pulling_frames(self):
        ipad = Mock()
        for change in (dict(run='other'), dict(systems=2), dict(testCopy=False), dict(programs=[])):
            ipad.reset_mock()
            state = dict(run='test', systems=1, testCopy=True, programs=['demo3d'])
            ipad.pull.return_value = json.dumps(dict(state, **change))
            with self.assertRaises(ValueError):
                collect(ipad, 'test', None)
            ipad.pull.assert_called_once_with('tmp/Neo98Device.json')
