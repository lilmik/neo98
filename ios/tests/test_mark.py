# SPDX-License-Identifier: GPL-2.0-or-later
"""Regression checks against local, complete measurements. No guest files required."""
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import unittest

IOS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(IOS))
from compare_mark import compare, read_run  # noqa: E402
from verify_mark import result  # noqa: E402


class MarkResults(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = Path(os.environ.get('NEO98_RESULTS', IOS.parent / 'build/ios/results')).resolve()
        cls.runs = [root / f'mark-{name}' for name in ('native', '80', '50')]
        if not (cls.runs[0] / 'result.json').exists():
            raise unittest.SkipTest('Run the native measurement first')
        cls.data = (cls.runs[0] / '3DMark.log').read_bytes()
        cls.record = json.loads((cls.runs[0] / 'result.json').read_text())
        cls.resolution = cls.record['resolution']

    def test_recover_measured_score(self):
        self.assertEqual(result(self.data, self.resolution)['marks'], self.record['marks'])

    def test_reject_wrong_mode(self):
        with self.assertRaises(ValueError):
            result(self.data, '640x480')

    def test_reject_tampered_or_partial_log(self):
        changes = (
            (rb'^MARK begin custom=1 uncapped=1', b'MARK begin custom=1 uncapped=0'),
            (rb'^MARK t=(.*?) surface=\d+x\d+', rb'MARK t=\1 surface=640x480'),
            (rb'^MARK t=[\d.]+ ', b'MARK t=999999.99 '),
            (rb' mode=\d+x\d+x32 ', b' '),
            (rb'^MARK render=\d+x\d+', b'MARK render=640x480'),
            (rb'3DMark - Display Window', b'Unrelated window'),
            (rb'32 bit textures', b'16 bit textures'),
            (rb'Double Frame Buffer', b'Triple Frame Buffer'),
            (rb'D3D Hardware T&&L optimizations', b'Software'),
            (rb'^METAL pipeline key=.*', b''),
            (rb'success=1', b'success=0'),
            (rb'\bready=[01] ', b'ready=2 '),
            (rb'^METAL passes=.*', b''),
            (rb'load_clears=\d+', b'load_clears=0'),
            (rb'3DMark2000 Overall Score', b'Options'),
            (rb'3D marks', b'CPU marks'),
            (rb'^MARK done .*', b''),
        )
        for before, after in changes:
            with self.subTest(field=before):
                modified, n = re.subn(before, after, self.data, flags=re.M)
                self.assertGreater(n, 0)
                with self.assertRaises(ValueError):
                    result(modified, self.resolution)

    def test_reject_mixed_logs(self):
        for content in [self.data * 2, self.data + b'\nMARK error\n']:
            with self.assertRaises(ValueError):
                result(content, self.resolution)

    def test_incomplete_or_duplicate_set(self):
        with self.assertRaises(ValueError):
            compare(self.runs[:1])
        with self.assertRaises(ValueError):
            compare(self.runs + self.runs)

    def test_incomplete_image(self):
        with tempfile.TemporaryDirectory() as temporary:
            folder = Path(temporary)
            for name in ('settings.json', 'result.json', '3DMark.log'):
                (folder / name).symlink_to(self.runs[0] / name)
            png = (self.runs[0] / 'result.png').read_bytes()
            (folder / 'result.png').write_bytes(png[:-12])
            with self.assertRaisesRegex(ValueError, 'truncated'):
                read_run(folder)

    def test_transfer_matches_device(self):
        with tempfile.TemporaryDirectory() as temporary:
            folder = Path(temporary)
            for name in ('result.png', 'settings.json', 'result.json'):
                (folder / name).symlink_to(self.runs[0] / name)
            if self.record.get('physical'):
                incorrect = re.sub(rb' pitch=\d+', b' pitch=2', self.data)
            else:
                incorrect = re.sub(rb' staged=\d+', b' staged=0', self.data)
                # Keep the counters in sync so only the transfer check fails.
                (folder / 'result.json').unlink()
                report = json.loads((self.runs[0] / 'result.json').read_text())
                report['metal']['staged'] = 0
                (folder / 'result.json').write_text(json.dumps(report))
            (folder / '3DMark.log').write_bytes(incorrect)
            with self.assertRaisesRegex(ValueError, 'shared Metal|simulator texture'):
                read_run(folder)

    def test_comparable_and_changed_hosts(self):
        if not all((r / 'result.json').exists() for r in self.runs):
            self.skipTest('Run both reduced scales first')
        checked = compare(self.runs)['measurements']
        self.assertEqual(checked['native']['marks'], [self.record['marks']])
        with tempfile.TemporaryDirectory() as temporary:
            fake = Path(temporary)
            for name in ('settings.json', 'result.json'):
                data = json.loads((self.runs[0] / name).read_text())
                data['host_sha256'] = '0' * 64
                (fake / name).write_text(json.dumps(data))
            for name in ('3DMark.log', 'result.png'):
                (fake / name).symlink_to(self.runs[0] / name)
            with self.assertRaisesRegex(ValueError, 'Different host'):
                compare([fake, *self.runs[1:]])


if __name__ == '__main__':
    unittest.main()
