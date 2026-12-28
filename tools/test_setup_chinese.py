#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Simplified Chinese setup regression cases, without a Windows image or a key."""
import contextlib
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import setup_win98 as setup


class ChineseSetup(unittest.TestCase):
    def setUp(self):
        language = patch.object(setup, 'language', 'CN')
        language.start()
        self.addCleanup(language.stop)

    def test_write_counter_ignores_cd_and_unavailable_monitor(self):
        disk = b'ide0-hd0: idle_time_ns=90\r\nRead: 4096 8 0 0\r\nWrite: 123456 42 0 0\r\n'
        table = disk.replace(b'Read:', b'    bytes    operations    total_time_ns    merged\r\nRead:')
        cd = b'ide1-cd0: idle_time_ns=0\nRead: 123 1 0 0\nWrite: 0 0 0 0\n'
        with patch.object(setup.socket, 'socket') as sock, patch.object(setup, 'monitor_reply') as reply:
            for output, expected in ((disk + cd, 123456), (cd + table, 123456), (cd, None),
                                     (b'ide0-hd0:\n' + cd, None), (b'unsupported', None)):
                reply.side_effect = [b'(qemu) ', output]
                self.assertEqual(setup.guest_disk_writes('test'), expected)
            sock.return_value.__enter__.return_value.connect.side_effect = TimeoutError
            self.assertIsNone(setup.guest_disk_writes('test'))

    def test_mac_stage_default_and_opt_out(self):
        with patch.dict(os.environ), patch.object(sys, 'platform', 'darwin'):
            os.environ.pop('NEO98_STAGE_SETUP', None)
            self.assertTrue(setup.use_staged_setup())
            os.environ['NEO98_STAGE_SETUP'] = '0'
            self.assertFalse(setup.use_staged_setup())
            os.environ['NEO98_STAGE_SETUP'] = '1'
            with patch.object(setup, 'language', 'EN'):
                self.assertFalse(setup.use_staged_setup())
        with patch.dict(os.environ), patch.object(sys, 'platform', 'linux'):
            os.environ.pop('NEO98_STAGE_SETUP', None)
            self.assertFalse(setup.use_staged_setup())
            os.environ['NEO98_STAGE_SETUP'] = '1'
            self.assertTrue(setup.use_staged_setup())

    def test_models_checked_before_start(self):
        with patch.object(setup, 'use_toolkit'), patch.object(setup.shutil, 'which', return_value='tool'), \
                patch.object(subprocess, 'run') as run:
            run.return_value.stdout = 'eng\nchi_sim\n'
            setup.require_commands()
            run.return_value.stdout = 'eng\n'
            with self.assertRaisesRegex(RuntimeError, 'chi_sim'):
                setup.require_commands()
            run.side_effect = subprocess.TimeoutExpired('tesseract', 10)
            with self.assertRaisesRegex(RuntimeError, 'Tesseract'):
                setup.require_commands()
            with patch.object(setup, 'language', 'EN'):
                setup.require_commands()

    def test_wizard_transitions_are_private_and_idempotent(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            screen = base / 'test.ppm'
            live = setup.SetupPreview(base / 'socket', base, base / 'preview.png')
            try:
                handled = {}
                with patch.object(setup, 'screen_text') as read, patch.object(setup, 'send_keys') as send, \
                        contextlib.redirect_stdout(io.StringIO()):
                    for text, keys, private in (
                            ('用 户 信 息', ('ret',), True),
                            ('最终用户许可协议', ('alt-a', 'ret'), True),
                            ('在下面的框内键入产 品 密 铀', ('ret',), True),
                            ('启动向导已经保存所有情息', ('ret',), False)):
                        read.return_value = text
                        setup.handle_setup_dialog(live, screen, handled)
                        setup.handle_setup_dialog(live, screen, handled)
                        send.assert_called_once_with(live, *keys)
                        self.assertEqual(live.private_wizard, private)
                        send.reset_mock()
            finally:
                live.close()

    def test_rejected_key_does_not_advance(self):
        for message in ('产品密钼无效', '产品密钥无法用于自动安装', '产品密钥不正确'):
            with self.subTest(message=message), patch.object(setup, 'screen_text', return_value=message), \
                    patch.object(setup, 'send_keys') as send:
                with self.assertRaises(setup.KeyRejected):
                    setup.handle_setup_dialog(None, None, {})
                send.assert_not_called()

    def test_private_frame_only_saved_for_ocr(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            live = setup.SetupPreview(base / 'socket', base, base / 'preview.png')
            try:
                live.private_wizard = True
                live.screen.write_bytes(b'P6\n1 1\n255\nabc')
                with patch.object(setup, 'capture_screen', return_value=True):
                    live.frame()
                    self.assertFalse(live.preview.exists())
                    live.private_wizard = False
                    live.frame()
                    self.assertTrue(live.preview.is_file())
            finally:
                live.close()

    def test_idle_preview_and_ocr_back_off_until_a_new_frame(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            live = setup.SetupPreview(base / 'socket', base, base / 'preview.png')
            try:
                live.screen.write_bytes(b'P6\n1 1\n255\nabc')
                with patch.object(setup, 'capture_screen', return_value=True) as capture, \
                        patch.object(setup.time, 'monotonic', return_value=1) as clock, \
                        patch.object(setup, 'screen_text', return_value='installing') as read:
                    live.frame()
                    first = live.preview.read_bytes()
                    live.text()
                    live.future.result(timeout=2)
                    self.assertEqual(live.text(), 'installing')
                    for step in range(1, 21):
                        clock.return_value = 1 + step / 2
                        live.frame()
                        live.text()
                    self.assertLessEqual(capture.call_count, 7)
                    self.assertEqual(read.call_count, 1)
                    clock.return_value = 21
                    live.frame()
                    live.text()
                    live.future.result(timeout=2)
                    self.assertEqual(live.text(), 'installing')
                    self.assertEqual(read.call_count, 2)
                    live.screen.write_bytes(b'P6\n1 1\n255\nxyz')
                    clock.return_value = 23
                    live.frame()
                    self.assertNotEqual(first, live.preview.read_bytes())
            finally:
                live.close()

    def test_headless_only_captures_for_ocr(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            live = setup.SetupPreview(base / 'socket', base, None)
            try:
                live.screen.write_bytes(b'P6\n1 1\n255\nabc')
                with patch.object(setup, 'capture_screen', return_value=True) as capture, \
                        patch.object(setup, 'screen_text', return_value='installing'):
                    for _ in range(20):
                        live.frame()
                    capture.assert_not_called()
                    live.text()
                    live.future.result(timeout=2)
                    self.assertEqual(live.text(), 'installing')
                    capture.assert_called_once()
            finally:
                live.close()

    def test_only_selected_cd_data_is_staged(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            disc = base / 'test.iso'
            disc.write_bytes(b'SET' + b'\0' * (setup.CD_SECTOR - 3) + b'SMART')
            source = {setup.LANGUAGES['CN']['setup']: (0, 3, 0),
                      'SMARTDRV.EXE': (1, 5, 0), 'OTHER': (2, 3, 2)}
            with patch.object(setup.win98_iso, 'setup_files', return_value=source), \
                    patch.object(setup, 'run'), patch.object(setup, 'fat_copy') as copy:
                setup.stage_cabinets(disc, base / 'disk', base)
                self.assertEqual([c.args[1] for c in copy.call_args_list], [b'SET', b'SMART'])
                self.assertTrue(all(c.args[2].startswith('::/NEO98/WIN98/') for c in copy.call_args_list))
                source['SMARTDRV.EXE'] = (1, 6, 0)
                with self.assertRaisesRegex(RuntimeError, 'Truncated'):
                    setup.stage_cabinets(disc, base / 'disk', base)

    @unittest.skipUnless(all(shutil.which(name) for name in ('mformat', 'mmd', 'mcopy')), 'needs mtools')
    def test_repair_same_size_corruption_offline(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            disk, iso = base / 'test.raw', base / 'test.iso'
            setup.prepare_disk(disk)
            volume = f'{disk}@@{setup.PARTITION_OFFSET}'
            original = b'CAB test data ' * 1024
            iso.write_bytes(original)
            for directory in ('NEO98', 'NEO98/WIN98', 'WINDOWS', 'WINDOWS/SYSTEM', 'WINDOWS/SYSTEM/PRECOPY'):
                setup.run('mmd', '-i', volume, '::/' + directory)
            for directory in ('NEO98/WIN98', 'WINDOWS/SYSTEM/PRECOPY', 'WINDOWS'):
                setup.fat_copy(volume, b'?' * len(original), f'::/{directory}/BASE6.CAB', base)
            sources = {'BASE6.CAB': (0, len(original), 0)}
            with patch.object(setup.win98_iso, 'setup_files', return_value=sources), \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(setup.verify_precopy(iso, disk), 2)
                self.assertEqual(setup.verify_precopy(iso, disk), 0)
            self.assertEqual(iso.read_bytes(), original)
            untouched = subprocess.check_output(['mcopy', '-i', volume, '::/WINDOWS/BASE6.CAB', '-'])
            self.assertEqual(untouched, b'?' * len(original))


if __name__ == '__main__':
    unittest.main()
