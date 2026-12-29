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
from ipad_browser import measure  # noqa: E402
from ipad_metal import check  # noqa: E402


class IPadTransfer(unittest.TestCase):
    def setUp(self):
        # Don't probe a connected device when running the offline suite.
        self.ipad = object.__new__(IPad)
        self.ipad.domain = ['--domain-type', 'appDataContainer']
        self.ipad.command = Mock()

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
            self.assertEqual(json.loads(command.args[-1])['NEO98_NET_OFFLINE'], '1')
            ipad.command.reset_mock()
            self.assertEqual(measure(ipad, machine, out, collect=True), result)
            self.assertEqual(ipad.command.call_count, 1)
            for key, value in [('home_ms', 80), ('desktop', [615, 820]), ('machine', 'other')]:
                previous = state[key]
                state[key] = value
                self.assertRaises(ValueError, measure, ipad, machine, out, True)
                state[key] = previous

            out = ipad.app / 'local'
            (ipad.app / 'Neo98').write_bytes(b'--test-browser-bench')
            state.update(local_ms=210, work_cpu_ms=205, js_ms=40, layout_ms=50,
                         scroll_ms=60, checksum=58887, scroll_y=768)
            measure(ipad, machine, out, local_page=True)
            self.assertIn('--test-browser-bench', ipad.command.call_args.kwargs['launch'])
            self.assertTrue((out / 'browser.png').is_file())
            self.assertRaises(ValueError, measure, ipad, machine, out, True)
            state['scroll_y'] = 0
            self.assertRaises(ValueError, measure, ipad, machine, out, True, True)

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
