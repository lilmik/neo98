#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Time the default machine launcher and idle process on a scratch X11 desktop."""
import argparse
import json
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import threading
import time

from guest_drive import ROOT, clone, environment


def sample(args, index):
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        base = Path(tmp)
        machine = base / "drive"
        clone(args.root.resolve(), machine)
        config = base / "config/neo98"
        config.mkdir(parents=True)
        (config / "machine-path").write_text(str(machine) + "\n")
        (config / "settings.ini").write_text("seamless = 0\nonline = 0\naudio.microphone = 0\n")
        picture = base / "desktop.png"
        steps = ("0:wait=Progman;0:wait=Shell_TrayWnd;0:shot=" + str(picture)
                 + f";{args.seconds + 5}:menu=quit")
        env = dict(environment(machine, "fex"), NEO98_APP_MODE="1", SDL_VIDEODRIVER="x11",
                   NEO98_GPU="vulkan", NEO98_HOST_INPUT=steps, NEO98_HOST_STATS="1")
        env.pop("NEO98_WIN98_ROOT")
        env.pop("NEO98_LOG_TO_FILE", None)
        command = [args.binary.resolve(strict=True)]
        samples = []
        ready = None
        begin = time.monotonic()
        with subprocess.Popen(command, cwd=base, env=env, stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
            timer = threading.Timer(35 + args.seconds, proc.kill)
            timer.start()
            try:
                for line in proc.stdout:
                    if any(s in line for s in (b"FAULT BOX", b"CRASHREPORT", b"NEO98 HOST failed")):
                        proc.kill()
                        raise RuntimeError("Desktop failed")
                    if line.startswith(b"NEO98 HOST input wait=Shell_TrayWnd reached"):
                        ready = time.monotonic() - begin
                    match = re.match(rb"NEO98 HOST stats t=([\d.]+).*?cpu=([\d.]+)", line)
                    if match and float(match[1]) >= 4:
                        samples.append((float(match[1]), float(match[2])))
                assert proc.wait() == 0
            finally:
                timer.cancel()
        assert ready and picture.stat().st_size > 4096 and len(samples) > 1
        interval = samples[-1][0] - samples[0][0]
        assert interval >= args.seconds - 1.1, (interval, args.seconds)
        idle = (samples[-1][1] - samples[0][1]) / interval
        if index == 0:
            (args.output / "desktop.png").write_bytes(picture.read_bytes())
        return {"tray_ms": round(ready * 1000, 2), "idle_pct_one_core": round(idle * 100, 1),
                "idle_seconds": round(interval, 2)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--binary", type=Path, default=ROOT / "neo98-arm64")
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--seconds", type=int, default=10)
    parser.add_argument("--output", type=Path, default=ROOT / "build/check/startup")
    args = parser.parse_args()
    if args.rounds < 1 or args.seconds < 3:
        parser.error("At least one launch and three idle seconds required")
    args.output.mkdir(parents=True, exist_ok=True)
    rows = []
    for i in range(args.rounds):
        rows.append(sample(args, i))
        print(i + 1, rows[-1], flush=True)
    print("Median", {k: statistics.median(row[k] for row in rows) for k in rows[0]})
    (args.output / "results.json").write_text(json.dumps(rows, indent=2) + "\n")
