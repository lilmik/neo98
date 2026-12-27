#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check reuse eligibility, dispatcher relocation, changed bytes and remaps."""
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
for mode in ("check", "1"):
    for case in ("readonly", "writable", "cross"):
        env = dict(os.environ, NEO98_CPU="fex", NEO98_FEX_REUSE=mode, NEO98_FEX_STATS="1")
        test = subprocess.run([ROOT / "build/check/test-session", case], env=env, cwd=ROOT,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
        assert test.returncode == 0 and b"translation reuse PASS" in test.stdout, (case, test.stdout[-500:])
        counters = [tuple(map(int, fields)) for fields in re.findall(
            rb"NEO98 REUSE requested=\d+ hits=(\d+) checked=(\d+) mismatches=(\d+)", test.stdout)]
        hits = sum(hit for hit, _, _ in counters)
        assert (hits >= 2 if case == "readonly" else not hits), (case, counters)
        assert all(not fail and verified == (hit if mode == "check" else 0)
                   for hit, verified, fail in counters)
        print(f"Session reuse {mode} {case} OK, {hits} hits")
