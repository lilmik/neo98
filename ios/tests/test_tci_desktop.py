# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate the desktop timing and sampling reports without a Windows installation."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from benchmark_tci_desktop import metrics, summarize
from sample_tci_desktop import stack_counts


class DesktopResults(unittest.TestCase):
    def test_stable_foreground(self):
        stages = ('mount desktop logon notepad portrait landscape close reopen portrait '
                  'landscape close calculator paint wordpad stop').split()
        rows = [dict(boot=b, stage=s, wall_ms=20, cpu_ms=5)
                for b in (1, 2) for s in stages]
        for r in rows:
            if r['stage'] not in ('mount', 'stop'):
                r['foreground_ms'] = r['boot'] * 2
        result = metrics(rows)
        self.assertEqual(result['wall'], 600)
        self.assertEqual(result['cpu'], 150)
        self.assertEqual(result['ready_sum'], 80 + 26 * 3)
        self.assertEqual(result['notepad'], 3)
        self.assertRaises(ValueError, metrics, rows[:-1])

    def test_same_round_ratios(self):
        rounds = [dict(paths=dict(cpu=a), tuned=dict(cpu=b))
                  for a, b in [(100, 90), (200, 100), (400, 300)]]
        saved = summarize(rounds, ('paths', 'tuned'))['cpu']['time_saved_pct']['tuned']
        self.assertEqual(saved['median'], 25)

    def test_sample_accounting(self):
        trace = """Call graph:
    30 Thread_1   DispatchQueue_1: com.apple.main-thread
    + 28 main  (in test)
    +   12 Pe32::Image::BindImports()  (in test)
    +   ! 12 X86::Application::Store()  (in test)
    +   !   12 uc_mem_write  (in test)
    +   !     11 memory_region_transaction_commit_x86_64  (in test)
    +   10 tcg_qemu_tb_exec  (in test)
    +   ! 2 tb_gen_code_x86_64  (in test)
    +   6 usleep  (in test)
    +     6 nanosleep  (in test)
    + 2 kevent_id  (in test)
    15 Thread_2
"""
        result = stack_counts(trace)
        self.assertEqual(result['retained'], 22)
        self.assertEqual(result['import_writes_within_map_commit'], 11)
        self.assertEqual(result['samples'], dict(map_commit=11, other=1, interpreter=8, translation=2))
        alternate = trace.replace('Thread_1   DispatchQueue_1: com.apple.main-thread',
                                  'Thread_1: Main Thread   DispatchQueue_<multiple>')
        self.assertEqual(stack_counts(alternate), result)
        self.assertEqual(stack_counts(trace.replace('memory_region_transaction_commit_x86_64',
                                                    'neo98_commit')), result)
        self.assertRaises(ValueError, stack_counts, trace.replace('28 main', '27 main'))


if __name__ == '__main__':
    unittest.main()
