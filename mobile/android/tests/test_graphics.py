# SPDX-License-Identifier: GPL-2.0-or-later
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ANDROID = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ANDROID))
import benchmark_graphics as gfx
if __package__:
    from .test_benchmark import trace_row
else:
    from test_benchmark import trace_row


RENDERER = 'Renderer Vulkan: test, Android presentation available'
PNG = (b'\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR' + struct.pack('>II', 2560, 1600)
       + b'\x00\x00\x00\x00IEND\xaeB`\x82')


def sample(path, scene='grid', frames=48):
    software = path == 'software'
    direct = path == 'direct'
    return dict(status='ok', scene=scene, path=path, pace='paced',
                renderer='' if software else RENDERER, presentation_fallback=False,
                startup_us=500_000, wall_us=12_000_000, cpu_us=6_000_000,
                submit_us=2_000_000, frames=frames, p95_us=300_000, max_us=400_000,
                copied=0 if direct else frames, retries=0, guest_frames=96, flips=0 if software else 96,
                paced=96, updates=96, draws=0 if software else 200,
                batches=0 if software else 96, resident=frames if direct else 0,
                ram=0, readbacks=96 if path == 'readback' else 0,
                skipped=0, pipelines=0, uploads=0, blits=0, descriptors=0)


class GraphicsBenchmarkTests(unittest.TestCase):
    def test_default_render_and_control_flags_are_separate(self):
        mode = gfx.trial_mode
        self.assertEqual(mode('palette', 'direct', 'paced', 12), ('direct', 'palette direct paced 12'))
        self.assertEqual(mode('palette', 'serial', 'paced', 12, 'serial'), ('direct', 'palette direct paced 12'))
        self.assertEqual(mode('palette', 'direct', 'paced', 12, 'serial'),
                         ('direct', 'palette direct paced 12 overlap'))
        self.assertEqual(mode('layers', 'both-off', 'paced', 5, 'both-off'),
                         ('direct', 'layers direct paced 5 unmerged full'))
        self.assertEqual(mode('still', 'rebind', 'paced', 5, 'rebind'), ('direct', 'still direct paced 5 rebind'))
        self.assertEqual(mode('demo', 'readback', 'paced', 8), ('readback', 'demo readback paced 8'))

    def test_second_upload_is_bounded_and_optional(self):
        row = dict(sample('direct', 'palette'), draws=0, resident=0, ram=48,
                   alternate_ram=24, extra_ram_bytes=1024 * 768)
        gfx.verify_trial(row, 'palette', 'direct', 'paced', 12)
        self.assertEqual(gfx.metrics(row, 'palette')['extra_ram_bytes'], 1024 * 768)
        for change in ({'alternate_ram': 49}, {'extra_ram_bytes': 0}, {'extra_ram_bytes': (8 << 20) + 4}):
            with self.assertRaises(RuntimeError):
                gfx.verify_trial({**row, **change}, 'palette', 'direct', 'paced', 12)
        with self.assertRaises(RuntimeError):
            gfx.check_control({'serial': dict(row, alternate_ram=0), 'direct': row}, 'serial')

    def test_window_breakdown_cannot_double_count(self):
        row = dict(sample('direct'), late_frames=2, late_us=49000, late_submit_us=20000,
                   gpu_us={k: 100000 for k in gfx.STAGES}, late_gpu_us={k: 3000 for k in gfx.STAGES})
        gfx.verify_trial(row, 'grid', 'direct', 'paced', 12)
        self.assertAlmostEqual(gfx.metrics(row, 'grid')['window_ms_per_delivery'], 100 / 48)
        for change in ({'late_frames': 3}, {'submit_us': 400000}, {'late_submit_us': 13000}):
            with self.assertRaises(RuntimeError):
                gfx.verify_trial({**row, **change}, 'grid', 'direct', 'paced', 12)

    def test_compare_enforces_both_color_and_exact_batch_checks(self):
        with patch.object(gfx.subprocess, 'run') as compare, redirect_stdout(StringIO()):
            result = compare.return_value
            result.returncode, result.stderr = 0, ''
            result.stdout = 'layers pixels=1943552 exact=0 max=4\n'
            args = (Path('compare-graphics'), 'layers', Path('captures'))
            self.assertEqual(gfx.compare_images(*args, 'software', 3)['max'], '4')
            self.assertEqual([s.parent.name for s in compare.call_args.args[0][-2:]], ['03-software', '03-direct'])
            with self.assertRaises(RuntimeError):
                gfx.compare_images(*args, 'both-off', 3)
            result.returncode = 5
            with self.assertRaises(RuntimeError):
                gfx.compare_images(*args, 'software', 3)

    def test_comparison_must_exercise_the_intended_feature(self):
        pair = {'rebind': dict(binding_writes=63, binding_skips=0), 'direct': dict(binding_writes=40, binding_skips=23)}
        gfx.check_control(pair, 'rebind')
        pair['direct']['binding_skips'] = 0
        with self.assertRaises(RuntimeError):
            gfx.check_control(pair, 'rebind')
        gfx.check_control({'serial': dict(alternate_ram=0), 'direct': dict(alternate_ram=20)}, 'serial')
        with self.assertRaises(RuntimeError):
            gfx.check_control({'serial': dict(alternate_ram=0), 'direct': dict(alternate_ram=0)}, 'serial')
        pair = {'both-off': dict(merged_draws=0, dp2_reuse=0), 'direct': dict(merged_draws=15, dp2_reuse=256)}
        gfx.check_control(pair, 'both-off')
        pair['direct']['dp2_reuse'] = 0
        with self.assertRaises(RuntimeError):
            gfx.check_control(pair, 'both-off')
        self.assertEqual(gfx.order_for('demo', 'direct', 1, 'converted'), ['converted', 'direct'])

    def test_alternates_path_order(self):
        for scene, baseline in gfx.BASELINE.items():
            with self.subTest(scene=scene):
                self.assertEqual(gfx.order_for(scene, 'baseline', 0), [baseline, 'direct'])
                self.assertEqual(gfx.order_for(scene, 'baseline', 1), ['direct', baseline])
                self.assertEqual(gfx.order_for(scene, 'direct', 0), ['direct', baseline])
                self.assertEqual(gfx.order_for(scene, 'direct', 1), [baseline, 'direct'])

    def test_paths_require_measured_delivery(self):
        for scene, path in (('grid', 'direct'), ('grid', 'software'), ('layers', 'direct'), ('demo', 'readback')):
            gfx.verify_trial(sample(path, scene), scene, path, 'paced', 12)
        palette = dict(sample('direct', 'palette'), draws=0, resident=0, ram=48)
        gfx.verify_trial(palette, 'palette', 'direct', 'paced', 12)
        with self.assertRaises(RuntimeError):
            gfx.verify_trial(dict(palette, ram=0), 'palette', 'direct', 'paced', 12)
        gfx.verify_trial(sample('direct', 'rgb555'), 'rgb555', 'direct', 'paced', 12)
        for change in ({'resident': 0, 'ram': 48}, {'resident': 47, 'ram': 1}, {'readbacks': 1},
                       {'draws': 0}, {'copied': 1},
                       {'renderer': ''}, {'presentation_fallback': True}, {'guest_frames': 0},
                       {'path': 'software'}, {'wall_us': 11_999_999}, {'frames': 0}):
            with self.subTest(change=change), self.assertRaises(RuntimeError):
                gfx.verify_trial({**sample('direct'), **change}, 'grid', 'direct', 'paced', 12)
        with self.assertRaises(RuntimeError):
            gfx.verify_trial({**sample('readback', 'demo'), 'readbacks': 0},
                             'demo', 'readback', 'paced', 12)
        with self.assertRaises(RuntimeError):
            gfx.verify_trial({**sample('software'), 'draws': 2}, 'grid', 'software', 'paced', 12)

    def test_browser_counters_and_result(self):
        row = {**sample('direct', 'browser'), **trace_row(),
               'ram': 48, 'resident': 0, 'draws': 0, 'title_ms': 2, 'home_ms': 3,
               'desktop': [1280, 800], 'home': [1280, 800], 'page_ms': 4,
               'js_ms': 1, 'layout_ms': 1, 'scroll_ms': 1, 'boot_cpu_ms': 1,
               'home_cpu_ms': 2, 'page_cpu_ms': 3, 'checksum': 58887, 'scroll_y': 768}
        gfx.verify_trial(row, 'browser', 'direct', 'paced', 12)
        values = gfx.metrics(row, 'browser')
        self.assertEqual(values['timed_total_ms'], 9)
        self.assertEqual(values['timed_cpu_ms'], 6)
        self.assertNotIn('delivery_fps', values)
        for change in ({'ram': 0}, {'copied': 2}, {'checksum': 0}, {'engine': 'unicorn'}):
            with self.subTest(change=change), self.assertRaises(RuntimeError):
                gfx.verify_trial({**row, **change}, 'browser', 'direct', 'paced', 12)

    def test_summary_uses_per_run_rates_and_matched_pairs(self):
        pairs = [dict(software=sample('software', frames=base), direct=sample('direct', frames=direct))
                 for base, direct in ((12, 120), (120, 120), (120, 12))]
        report = gfx.summarize(pairs, 'grid')
        self.assertEqual(report['medians']['software']['delivery_fps'], 10)
        self.assertEqual(report['medians']['direct']['guest_fps'], 8)
        self.assertEqual(report['medians']['direct']['cpu_ms_per_delivery'], 50)
        self.assertEqual(report['paired_change_percent']['delivery_fps'], 0)
        self.assertNotIn('resident', report['paired_change_percent'])

    def test_fixture_and_screenshot(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'fixture.exe'
            data = bytearray(90)
            data[:2] = b'MZ'
            struct.pack_into('<I', data, 60, 64)
            data[64:70] = b'PE\0\0\x4c\x01'
            data[88:90] = b'\x0b\x01'
            path.write_bytes(data + b'N98sceneClass\0N98scene hal\0N98scene rgb\0')
            gfx.check_fixture(path)
            path.write_bytes(b'MZ')
            with self.assertRaises(ValueError):
                gfx.check_fixture(path)
            picture = path.with_suffix('.png')
            picture.write_bytes(PNG)
            gfx.verify_screenshot(picture)
            picture.write_bytes(PNG[:-1])
            with self.assertRaises(RuntimeError):
                gfx.verify_screenshot(picture)

    def test_main_installs_once_and_preserves_each_result(self):
        with tempfile.TemporaryDirectory() as temp:
            apk, out = Path(temp) / 'test.apk', Path(temp) / 'out'
            with zipfile.ZipFile(apk, 'w') as archive:
                archive.writestr('lib/arm64-v8a/libneo98.so', b'Neo98Trial Neo98-Tablet-Trial N98done_ '
                                 b'"boot_trace" boot-only NEO98_FEX_CRC_MIXED Neo98GfxTrial "guest_frames"')
            argv = ['benchmark_graphics.py', '--serial', 'emulator-5554', '--apk', str(apk), '--out', str(out),
                    '--scene', 'demo', '--rounds', '2', '--first', 'direct']
            calls = []

            def trial(apk, picture, boot_only, *, graphics, fixture, install):
                self.assertTrue(boot_only)
                self.assertFalse(install)
                self.assertIsNone(fixture)
                scene, path, rate, seconds = graphics.split()
                calls.append(path)
                picture.write_bytes(PNG)
                return sample(path, scene)

            with patch.object(sys, 'argv', argv), patch.object(gfx, 'Tablet') as guard, redirect_stdout(StringIO()):
                tablet = guard.return_value
                tablet.pages = 4096
                tablet.trial.side_effect = trial
                gfx.main()
            tablet.run.assert_called_once_with('install', '-r', str(apk))
            self.assertEqual(calls, ['direct', 'readback', 'readback', 'direct'])
            self.assertEqual(len(list(out.glob('*/final.png'))), 4)
            self.assertEqual(len(list(out.glob('*/raw.json'))), 4)
            summary = json.loads((out / 'summary.json').read_text())
            self.assertEqual(summary['rounds'], 2)
            self.assertEqual(summary['medians']['direct']['delivery_fps'], 4)


if __name__ == '__main__':
    unittest.main()
