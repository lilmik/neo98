# SPDX-License-Identifier: GPL-2.0-or-later
"""Offline tests for iPad result collection. No device or Windows files required."""
import json
from pathlib import Path
import plistlib
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ipad_mark import IPad  # noqa: E402
from ipad_browser import energy_summary, measure, release_display  # noqa: E402
from ipad_metal import check  # noqa: E402


class IPadTransfer(unittest.TestCase):
    def setUp(self):
        # Don't probe a connected device when running the offline suite.
        self.ipad = object.__new__(IPad)
        self.ipad.domain = ['--domain-type', 'appDataContainer']
        self.ipad.command = Mock()
        self.ipad.phone = False

    @staticmethod
    def energy_fixture(optional=True):
        counters = dict(at_ms=100.0, cpu_ms=20.0, frames=10, pumps=20, sleeps=2, audio=0,
                        shared=100, resident=200, copies=3, unchanged=4, engine_us=5,
                        display_us=6, display_wait_us=7)
        if optional:
            counters.update(worker_us=8, main_us=9, direct_frames=10, pool_misses=11)
        samples = []
        for index, label in enumerate(('idle', 'pointer', 'home', 'browser')):
            base = {key: value + index * 20 for key, value in counters.items()}
            begin = dict(base, marker=label + '_begin', thermal=0, low_power=False)
            end = dict(base, marker=label + '_end', thermal=0, low_power=False)
            end.update(at_ms=begin['at_ms'] + 10, cpu_ms=begin['cpu_ms'] + 2,
                       frames=begin['frames'] + 2, pumps=begin['pumps'] + 3,
                       sleeps=begin['sleeps'] + 1, audio=begin['audio'] + 1,
                       shared=begin['shared'] + 4, resident=begin['resident'] + 5,
                       copies=begin['copies'] + 1, unchanged=begin['unchanged'] + 2,
                       engine_us=begin['engine_us'] + 6, display_us=begin['display_us'] + 7,
                       display_wait_us=begin['display_wait_us'] + 8)
            for key in ('worker_us', 'main_us', 'direct_frames', 'pool_misses'):
                if key in counters:
                    end[key] += 9
            samples.extend((begin, end))
        return dict(samples=samples, startup_us=dict(mount=1, fonts=2, registry=8,
                    replay=7, setup=3, video=4, start=5))

    def test_energy_summary_accepts_current_and_legacy_optional_counters(self):
        current = energy_summary(self.energy_fixture())
        self.assertEqual(current['home']['worker_us'], 9)
        self.assertEqual(current['home']['main_us'], 9)
        self.assertEqual(current['home']['direct_frames'], 9)
        self.assertEqual(current['home']['pool_misses'], 9)
        legacy = energy_summary(self.energy_fixture(optional=False))
        self.assertEqual(legacy['browser']['at_ms'], 10)
        self.assertNotIn('worker_us', legacy['browser'])

    def test_energy_summary_accepts_low_power_boolean_and_checks_tick_regressions(self):
        result = self.energy_fixture()
        begin, end = result['samples'][:2]
        tick = dict(begin, marker='tick', at_ms=105, cpu_ms=21, frames=11, pumps=21,
                    sleeps=2, audio=0, shared=102, resident=202, copies=3, unchanged=5,
                    engine_us=8, display_us=9, display_wait_us=10, worker_us=12,
                    main_us=12, direct_frames=12, pool_misses=13, low_power=False)
        result['samples'].insert(1, tick)
        energy_summary(result)
        tick['frames'] = end['frames'] + 1
        with self.assertRaisesRegex(ValueError, 'frames'):
            energy_summary(result)

    def test_energy_summary_rejects_invalid_samples_and_startup(self):
        mutations = []
        missing = self.energy_fixture()
        missing['samples'].pop()
        mutations.append(missing)
        duplicate = self.energy_fixture()
        duplicate['samples'].append(dict(duplicate['samples'][0]))
        mutations.append(duplicate)
        regressing = self.energy_fixture()
        regressing['samples'][1]['frames'] = regressing['samples'][0]['frames'] - 1
        mutations.append(regressing)
        cross_stage_regression = self.energy_fixture()
        cross_stage_regression['samples'][2]['frames'] = 1
        mutations.append(cross_stage_regression)
        nonfinite = self.energy_fixture()
        nonfinite['samples'][1]['cpu_ms'] = float('nan')
        mutations.append(nonfinite)
        hot = self.energy_fixture()
        hot['samples'][2]['thermal'] = 2
        mutations.append(hot)
        registry = self.energy_fixture()
        registry['startup_us']['registry'] = 6
        mutations.append(registry)
        replay = self.energy_fixture()
        replay['startup_us']['replay'] = 9
        mutations.append(replay)
        optional_mismatch = self.energy_fixture()
        del optional_mismatch['samples'][1]['worker_us']
        mutations.append(optional_mismatch)
        for result in mutations:
            with self.subTest(result=result):
                with self.assertRaises(ValueError):
                    energy_summary(result)

    @patch('ipad_browser.time.sleep')
    def test_release_display_accepts_auto_restore_receipt_and_checks_uuid(self, sleep):
        run = 'FBBAD4E5-11E7-42CE-ABE5-6FD5C0E5D902'
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            (out / 'run.txt').write_text(run.lower() + '\n')
            self.ipad.pull = Mock(return_value=json.dumps(
                dict(run=run, original=0.45, restored=0.46)))
            self.assertEqual(release_display(self.ipad, out), 'Display restored')
            self.assertEqual(self.ipad.pull.call_args.args[0], f'tmp/{run}-restored.json')
            self.assertEqual(json.loads((out / 'restored.json').read_text())['run'], run)
            sleep.assert_not_called()
            self.ipad.pull.return_value = json.dumps(
                dict(run='OTHER', original=0.45, restored=0.45))
            with self.assertRaisesRegex(ValueError, 'receipt'):
                release_display(self.ipad, out)
            self.ipad.pull.return_value = json.dumps(
                dict(run=run, original=0.1, restored=0.2))
            with self.assertRaisesRegex(ValueError, 'brightness'):
                release_display(self.ipad, out)

    @patch('ipad_browser.time.sleep')
    def test_release_display_reports_timeout(self, sleep):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            (out / 'run.txt').write_text('FBBAD4E5-11E7-42CE-ABE5-6FD5C0E5D902\n')
            self.ipad.pull = Mock(side_effect=RuntimeError('not ready'))
            with self.assertRaisesRegex(ValueError, 'Timed out'):
                release_display(self.ipad, out)
            self.assertEqual(sleep.call_count, 5)

    @patch('ipad_browser.time.sleep')
    def test_browser_launch_isolated_and_collect(self, sleep):
        machine = 'FBBAD4E5-11E7-42CE-ABE5-6FD5C0E5D902'
        ipad = self.ipad
        ipad.name, ipad.os, ipad.bundle = 'iPad', 'iPadOS', 'fixture'
        ipad.command.return_value = {'apps': [{'bundleVersion': '2'}]}
        with tempfile.TemporaryDirectory() as tmp:
            ipad.app = Path(tmp)
            (ipad.app / 'Neo98').write_bytes(b'--test-browser-home')
            (ipad.app / 'Info.plist').write_bytes(plistlib.dumps({'CFBundleVersion': '2'}))
            out = ipad.app / 'first'
            state = dict(status='ok', machine=machine, title_ms=100, home_ms=120,
                         home_cpu_ms=115, desktop=[820, 615])

            def pull(path):
                if path.endswith('.png'):
                    return b'\x89PNG\r\n\x1a\n' + bytes(8) + struct.pack('>II', 820, 615)
                return json.dumps(dict(state, run=(out / 'run.txt').read_text().strip()))

            ipad.pull = pull
            result = measure(ipad, machine, out)
            self.assertNotIn('machine', result)
            command = ipad.command.call_args
            args = command.kwargs['launch']
            for flag in ('--test-browser-home', '--test-copy', '--test-inspect', '--test-machine=' + machine):
                self.assertIn(flag, args)
            env = json.loads(command.args[-1])
            self.assertEqual(env['NEO98_NET_OFFLINE'], '1')
            self.assertNotIn('NEO98_PLANE_POOL', env)
            self.assertNotIn('NEO98_FLUTTER_TEXTURE', env)
            ipad.command.reset_mock()
            self.assertEqual(measure(ipad, machine, out, collect=True), result)
            self.assertEqual(ipad.command.call_count, 1)
            for key, value in [('home_ms', 80), ('desktop', [615, 820]), ('machine', 'other')]:
                previous = state[key]
                state[key] = value
                self.assertRaises(ValueError, measure, ipad, machine, out, True)
                state[key] = previous

            out = ipad.app / 'local'
            ipad.phone = True
            (ipad.app / 'Neo98').write_bytes(b'--test-browser-bench')
            state.update(local_ms=210, work_cpu_ms=205, js_ms=40, layout_ms=50,
                         scroll_ms=60, checksum=58887, scroll_y=768)
            measure(ipad, machine, out, local_page=True)
            self.assertIn('--test-browser-bench', ipad.command.call_args.kwargs['launch'])
            self.assertIn('--test-classic', ipad.command.call_args.kwargs['launch'])
            self.assertNotIn('--test-50', ipad.command.call_args.kwargs['launch'])
            self.assertTrue((out / 'browser.png').is_file())
            self.assertRaises(ValueError, measure, ipad, machine, out, True)
            state['scroll_y'] = 0
            self.assertRaises(ValueError, measure, ipad, machine, out, True, True)

            state.pop('local_ms')
            state.update(self.energy_fixture())
            energy_out = ipad.app / 'energy'
            (ipad.app / 'Neo98').write_bytes(b'--test-browser-home')
            out = energy_out
            measure(ipad, machine, energy_out, energy=True, plane_pool=5, flutter_texture=True)
            launch = ipad.command.call_args
            launch_env = json.loads(launch.args[-1])
            self.assertEqual(launch_env['NEO98_PLANE_POOL'], '5')
            self.assertEqual(launch_env['NEO98_FLUTTER_TEXTURE'], '1')
            self.assertIn('--test-energy', launch.kwargs['launch'])

    @patch('ipad_mark.time.sleep')
    def test_changing_log_retries_read_into_empty_destination(self, sleep):
        targets = []

        def transfer(*args):
            self.assertEqual(args[:2], ('copy', 'from'))
            path = Path(args[args.index('--destination') + 1])
            self.assertFalse(path.exists())
            targets.append(path)
            if len(targets) < 3:
                path.write_bytes(b'partial')
                raise RuntimeError('CoreDeviceError error 7000 (0x1B58)')
            path.write_bytes(b'complete')

        self.ipad.command.side_effect = transfer
        self.assertEqual(self.ipad.pull('tmp/3DMark.log'), b'complete')
        self.assertEqual(sleep.call_count, 2)
        self.assertEqual(len(set(targets)), 3)
        self.assertTrue(all(not f.exists() for f in targets))

    @patch('ipad_mark.time.sleep')
    def test_bounded_retries(self, sleep):
        for reason, expected in [('Device disconnected', 1), ('CoreDeviceError error 7000', 3)]:
            self.ipad.command.reset_mock()
            self.ipad.command.side_effect = RuntimeError(reason)
            with self.assertRaisesRegex(RuntimeError, reason):
                self.ipad.pull('tmp/3DMark.log')
            self.assertEqual(self.ipad.command.call_count, expected)
        self.assertEqual(sleep.call_count, 2)

    def test_reject_readings_from_other_or_incomplete_sessions(self):
        ready = dict(run='current', ready=True, systems=1, programs=['3dmark', 'dos'])
        self.ipad.pull = Mock(return_value=json.dumps(ready))
        self.assertEqual(self.ipad.status('current'), ready)
        self.assertEqual(self.ipad.status('current', ['dos']), ready)
        with self.assertRaises(ValueError):
            self.ipad.status('current', ['dos', 'notepad'])
        for changes in [dict(run='previous'), dict(ready=False), dict(systems=2), dict(programs=[])]:
            self.ipad.pull.return_value = json.dumps(dict(ready, **changes))
            with self.assertRaises(ValueError):
                self.ipad.status('current')

    @patch('ipad_mark.time.sleep')
    def test_wait_for_own_copy_not_previous_boot(self, sleep):
        state = dict(systems=1, testCopy=True, run='run', ready=True, phase='frame', programs=['dos'])
        self.ipad.pull = Mock(side_effect=[
            RuntimeError('missing status'), json.dumps(dict(state, run='previous')),
            json.dumps(dict(state, ready=False, phase='connected')), json.dumps(state)])
        self.assertEqual(self.ipad.wait_for_copy('run', ['dos']), state)
        self.assertEqual(sleep.call_count, 3)

    @patch('ipad_mark.time.sleep')
    def test_abort_if_started_copy_replaced_or_invalid(self, sleep):
        state = dict(systems=1, testCopy=True, run='run', ready=True, phase='frame', programs=['dos'])
        for changes in (dict(run='other'), dict(testCopy=False), dict(systems=2),
                        dict(programs=[]), dict(phase='stopped', ready=False)):
            self.ipad.pull = Mock(side_effect=[json.dumps(dict(state, ready=False)),
                                              json.dumps(dict(state, **changes))])
            with self.assertRaises(ValueError):
                self.ipad.wait_for_copy('run', ['dos'])
        with self.assertRaisesRegex(ValueError, 'collect'):
            self.ipad.wait_for_copy('run', ['dos'], timeout=0)

    @patch('ipad_mark.time.sleep')
    @patch('ipad_metal.uuid.uuid4', return_value='run')
    def test_metal_relaunch_ignores_previous_result(self, uuid, sleep):
        self.ipad.bundle = 'org.neo98.Neo98Mobile'
        self.ipad.pull = Mock(side_effect=[
            json.dumps(dict(run='previous', phase='stopped')),
            json.dumps(dict(run='RUN', phase='connected')),
            json.dumps(dict(run='RUN', phase='stopped')),
            b'CHECK result=0\n'])
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(check(self.ipad, 'passes', Path(folder)), 'pass')
            self.assertEqual((Path(folder) / 'passes.log').read_bytes(), b'CHECK result=0\n')
        self.ipad.command.assert_called_once()
        self.ipad.pull.assert_called_with('tmp/RUN.metal.log')
        self.assertEqual(sleep.call_count, 2)

    def test_launch_only_once(self):
        self.ipad.bundle = 'org.neo98.Neo98Mobile'
        self.ipad.command.side_effect = RuntimeError('CoreDeviceError error 7000')
        with self.assertRaises(RuntimeError):
            self.ipad.start('current', 'native')
        self.ipad.command.assert_called_once()


if __name__ == '__main__':
    unittest.main()
