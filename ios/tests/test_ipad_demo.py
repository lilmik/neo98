# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline checks for the Direct3D demo counters and transfer guard."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ipad_demo import BRIDGE_COUNTERS, collect, delivery_metrics, launch_options, metrics  # noqa: E402
from ipad_mark import RunReader  # noqa: E402

HEADER = ('seconds,presents,engine_us,draw_us,wait_us,display_us,gpu_us,submitted,tnl_primitives,dxt,'
          'shared,resident,copies,timed,completed,errors\n')
SAMPLES = (HEADER + '0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0\n'
           '2,10,12000,12,0,500,10,100,20000,9,2,5,1,1,1,0\n'
           '4,110,212000,92,1,600,50010,300,220000,109,2,105,1,98,99,0\n'
           '6,210,412000,172,2,700,100010,500,420000,209,2,205,1,198,199,0\n').encode()
MACHINE = '1BFC2C65-9A10-48B6-8B1D-CA6746A4AD50'
ENERGY = [dict(at_ms=100, thermal=0, battery=0.7, power=1, brightness=0.1, cpu_ms=10),
          dict(at_ms=1100, thermal=1, battery=0.6, power=1, brightness=0.1, cpu_ms=1510)]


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
        self.assertEqual(summary['delivery_count'], 601)
        self.assertNotIn('cpu_pct', summary)
        for run, uncapped in [('other', False), ('demo', True)]:
            with self.assertRaises(ValueError):
                delivery_metrics(data, run, uncapped)

    def test_invalid_delivery_reports(self):
        for times in ([], [0, 4, 6], [0, 5, 8, 8, 9], [0, 5, 7, 6, 10], [0, 5, float('nan'), 10]):
            with self.assertRaises(ValueError):
                delivery_metrics(json.dumps(dict(run='demo', uncapped=True, seconds=times)), 'demo', True)

    def test_optional_physical_delivery_samples(self):
        timing = dict(run='demo', uncapped=True, status='ok', seconds=list(range(12)), samples=ENERGY,
                      direct_frames=12, pool_misses=3)
        summary = delivery_metrics(json.dumps(timing), 'demo', True)
        self.assertEqual(summary['thermal_min'], 0)
        self.assertEqual(summary['thermal_max'], 1)
        self.assertEqual(summary['battery_end'], 0.6)
        self.assertEqual(summary['cpu_pct'], 150)
        self.assertEqual(summary['direct_frames'], 12)
        self.assertEqual(summary['pool_misses'], 3)
        for change in (dict(thermal=2), dict(thermal=4), dict(cpu_ms=float('nan')),
                       dict(cpu_ms=0), dict(at_ms=100), dict(battery=2), dict(power=True),
                       dict(brightness=1.1)):
            hot = dict(timing, samples=[ENERGY[0], dict(ENERGY[1], **change)])
            with self.assertRaises(ValueError):
                delivery_metrics(json.dumps(hot), 'demo', True)
        for change in (dict(samples=[]), dict(direct_frames=-1), dict(pool_misses=True),
                       dict(status='interrupted')):
            with self.assertRaises(ValueError):
                delivery_metrics(json.dumps(dict(timing, **change)), 'demo', True)

    def test_launch_options_preserve_single_drive_and_select_physical_machine(self):
        flags, env = launch_options('demo', False, None, False, False)
        self.assertEqual(flags, ['--test-start', '--test-copy', '--test-demo', '--test-50'])
        self.assertEqual(env, dict(NEO98_TEST_RUN='demo', NEO98_PROFILE='1', NEO98_UNCAPPED='1'))
        flags, env = launch_options('demo', True, MACHINE, True, True)
        self.assertIn('--test-machine=' + MACHINE, flags)
        self.assertIn('--test-inspect', flags)
        self.assertIn('--test-copy', flags)
        self.assertIn('--test-dim', flags)
        self.assertNotIn('NEO98_UNCAPPED', env)
        self.assertEqual(env['NEO98_FLUTTER_TEXTURE'], '1')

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

    def test_selected_machine_wait_rejects_wrong_drive(self):
        reader = RunReader()
        state = dict(run='demo', testCopy=True, systems=2, id=MACHINE, ready=True,
                     programs=['demo3d'], phase='ready')
        reader.run_states = Mock(return_value=iter([dict(state, id='', ready=False), state]))
        self.assertEqual(reader.wait_for_copy('demo', ['demo3d'], machine=MACHINE), state)
        for change in (dict(id='other'), dict(id=''), dict(systems=0), dict(testCopy=False)):
            reader.run_states.return_value = iter([dict(state, **change)])
            with self.assertRaises(ValueError):
                reader.wait_for_copy('demo', ['demo3d'], machine=MACHINE)
        reader.run_states.return_value = iter([state])
        with self.assertRaises(ValueError):
            reader.wait_for_copy('demo', ['demo3d'])

    @patch('ipad_demo.release_display')
    @patch('ipad_demo.sha', return_value='hash')
    def test_collect_selected_drive_without_ids_and_restore_brightness(self, sha, release):
        ipad = Mock(name='ipad')
        ipad.name, ipad.os, ipad.app = 'iPad Air', 'iPadOS', Path('/app')
        state = dict(run='demo', testCopy=True, systems=2, id=MACHINE, programs=['demo3d'], phase='stopped')
        frame = b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR' + struct.pack('>II', 1024, 768)
        timing = json.dumps(dict(run='demo', uncapped=True, seconds=list(range(12)), samples=ENERGY,
                                 direct_frames=12, pool_misses=0)).encode()
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            ipad.pull.side_effect = [json.dumps(dict(state, id='wrong'))]
            with self.assertRaises(ValueError):
                collect(ipad, 'demo', out, machine=MACHINE)
            ipad.pull.side_effect = [json.dumps(state), timing, frame, SAMPLES]
            release.side_effect = ValueError('restore receipt unavailable')
            with self.assertRaisesRegex(ValueError, 'restore receipt'):
                collect(ipad, 'demo', out, machine=MACHINE, dim=True)
            self.assertFalse((out / 'summary.json').exists())
            release.reset_mock()
            release.side_effect = None
            ipad.pull.side_effect = [json.dumps(state), timing, frame, SAMPLES]
            with patch('builtins.print'):
                collect(ipad, 'demo', out, machine=MACHINE, dim=True)
            release.assert_called_once_with(ipad, out)
            raw = (out / 'summary.json').read_text()
            self.assertNotIn(MACHINE, raw)
            self.assertEqual(json.loads(raw)['direct_frames'], 12)
