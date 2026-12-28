#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check benchmark measurement and scripting without launching Windows."""
from pathlib import Path
import tempfile
import unittest

import benchmark_macos_games as bench


class MetricsTest(unittest.TestCase):
    def test_window_repeats_and_stalls(self):
        events = [(1800000, 1), (2000000, 0), (2016000, 1), (2032000, 0),
                  (2080000, 1), (2100000, 1)]
        log = b"".join(b"NEO98 DISPLAY us=%d hal=0 paced=0 changed=%d\n" % pair for pair in events)
        stats = bench.frame_stats(log, 2, 2.1)
        self.assertEqual(stats["intervals"], 3)
        self.assertEqual(stats["sdl_fps"], 37.5)
        self.assertEqual(stats["changed_fps"], 25)
        self.assertEqual(stats["over_25_ms"], 1)
        self.assertEqual(stats["max_ms"], 48)
        self.assertEqual(stats["p95_ms"], 44.8)

    def test_missing_or_legacy_counters_are_not_zero_fps(self):
        self.assertIsNone(bench.frame_stats(b"NEO98 HOST stats t=3 presents=4", 0, 10))
        for suffix in (b"", b" changed=-1"):
            log = b"".join(b"NEO98 DISPLAY us=%d hal=0 paced=0" % t + suffix + b"\n"
                           for t in (100, 16000, 33000))
            self.assertNotIn("changed_fps", bench.frame_stats(log, 0, 1))

    def test_score_needs_finished_demo(self):
        with self.assertRaises(ValueError):
            bench.timedemo(b"Playing demo from demo1.dem.")
        self.assertEqual(bench.timedemo(b"969 frames   8.0 seconds 121.5 fps\r\n"),
                         {"frames": 969, "seconds": 8.0, "fps": 121.5})

    def test_score_is_read_from_the_overall_dialog_only(self):
        title = (b"NEO98 HOST tops foreground=847\n"
                 b"NEO98 HOST top id=847 class=#32770 title=3DMark2000 Overall Score\n")
        labels = (b"NEO98 HOST child id=1 visible=1 frame=2,3,4,5 class=Static title=3D marks\n"
                  b"NEO98 HOST child id=2 visible=1 frame=1,3,2,5 class=Static title=4310\n"
                  b"NEO98 HOST child id=3 visible=1 frame=1,1,2,2 class=Static title=1024\n")
        self.assertEqual(bench.mark_score(title + labels), 4310)
        with self.assertRaises(ValueError):
            bench.mark_score(labels)
        with self.assertRaises(ValueError):
            bench.mark_score(title + labels + title + labels.replace(b"4310", b"9999"))

    def test_captures_do_not_stall_timed_scenes(self):
        for case in ("demo3d", "winquake", "glquake"):
            duration = bench.CASES[case][-1]
            steps = bench.inputs(case, duration, Path("samples")).split(";")
            first = min(float(s.split(":")[0]) for s in steps if ":shot=" in s)
            self.assertGreaterEqual(first, duration if case == "demo3d" else duration - 1)
            self.assertTrue(steps[-1].endswith(":menu=quit"))

    def test_copied_games_start_with_a_fresh_console(self):
        with tempfile.TemporaryDirectory() as base:
            games, drive = Path(base) / "games", Path(base) / "C"
            q = games / "QUAKE"
            (q / "ID1").mkdir(parents=True)
            (q / "WINQUAKE.EXE").touch()
            old = q / "ID1/QCONSOLE.LOG"
            old.write_bytes(b"stale")
            target = bench.prepare("winquake", games, drive)
            self.assertTrue(target.is_file())
            self.assertFalse((target.parent / "ID1/QCONSOLE.LOG").exists())
            self.assertEqual(old.read_bytes(), b"stale")

    def test_openttd_profile_is_separate(self):
        with tempfile.TemporaryDirectory() as base:
            drive = Path(base) / "C"
            fonts = drive / "WINDOWS/FONTS"
            fonts.mkdir(parents=True)
            (fonts / "SIMSUN.TTF").touch()
            (drive / "OTTD").mkdir()
            (drive / "OTTD/openttd.exe").touch()
            cfg = drive / "OTTD/openttd.cfg"
            cfg.write_text("custom")
            bench.prepare("openttd", None, drive)
            profile = (drive / "OTTD/NEO98.CFG").read_text()
            self.assertEqual(profile.count("SIMSUN.TTF"), 4)
            self.assertIn("sprite_cache_size_px = 32", profile)
            self.assertEqual(cfg.read_text(), "custom")
            with self.assertRaises(FileExistsError):
                bench.prepare("openttd", None, drive)

    def test_western_control_appends_only_the_two_code_pages(self):
        with tempfile.TemporaryDirectory() as base:
            drive = Path(base) / "C"
            drive.mkdir()
            (drive / ".neo98-ansi").write_bytes(b"936\n")
            journal = bench.verify.win98_c.journal(drive)
            sig = bench.win98_folder.JOURNAL_SIGNATURE
            journal.write_bytes(sig)
            bench.western_control(drive)
            body = journal.read_bytes()[len(sig):]
            self.assertIn(b"1252\0", body)
            self.assertIn(b"437\0", body)
            self.assertEqual([name for _, _, name in bench.win98_folder.journal_walk(body)], ["ACP", "OEMCP"])
            self.assertFalse((drive / ".neo98-ansi").exists())


if __name__ == "__main__":
    unittest.main()
