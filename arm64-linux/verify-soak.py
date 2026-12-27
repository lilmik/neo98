#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the installed Direct3D demo continuously and sample the host process."""
import argparse
from importlib import import_module
import json
import os
from pathlib import Path
import re
import statistics
import subprocess
import tempfile
import time

from guest_drive import ROOT, clone, environment

graphics = import_module("verify-graphics")


def run(args):
    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        base = Path(tmp)
        volume = base / "win98"
        clone(args.root.resolve(), volume)
        demo = volume / "NEODEMO" / "DEMO3D.EXE"
        if not demo.is_file():
            raise SystemExit("Install the Neo98 demos on the test machine first")
        env = dict(environment(volume, "fex"), SDL_VIDEODRIVER="x11", NEO98_FRAME_TIMES="1",
                   NEO98_GPU="vulkan", NEO98_FRAME_STATS="1")
        shot = base / "end.png"
        cmd = [ROOT / "neo98-arm64", "--drive-c", volume, "--offline", "--no-microphone",
               "--no-seamless", "--desktop", "1024x768", "--time-limit", str(args.seconds), "--refresh-rate", "60",
               "--crash-report-dir", base / "crashes", "--screenshot", shot,
               "--exe", r"C:\NEODEMO\DEMO3D.EXE", "--command", "DEMO3D.EXE 1024x768 32 detail=2"]
        ticks = os.sysconf("SC_CLK_TCK")
        samples = []
        start = time.monotonic()
        with (base / "host.log").open("wb") as log:
            with subprocess.Popen(cmd, env=env, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT) as proc:
                info = Path("/proc") / str(proc.pid)
                try:
                    while True:
                        try:
                            proc.wait(timeout=5)
                            break
                        except subprocess.TimeoutExpired:
                            elapsed = time.monotonic() - start
                            if elapsed > args.seconds + 45:
                                raise RuntimeError("Host did not shut down")
                            try:
                                status = (info / "status").read_text()
                                stat = (info / "stat").read_text().rsplit(")", 1)[1].split()
                            except (FileNotFoundError, ProcessLookupError):
                                proc.wait(timeout=5)
                                break
                            if proc.poll() is not None:
                                break
                            rss = re.search(r"VmRSS:\s+(\d+)", status)
                            if not rss:
                                continue
                            cpu = sum(map(int, stat[11:13])) / ticks
                            samples.append([round(elapsed, 2), round(int(rss[1]) / 1024, 1), round(cpu, 2)])
                            if len(samples) % 12 == 0:
                                print(f"{elapsed:.0f}s  RSS {samples[-1][1]} MiB", flush=True)
                finally:
                    if proc.poll() is None:
                        proc.kill()
        log = (base / "host.log").read_bytes()
        assert proc.returncode == 124 and shot.is_file(), proc.returncode
        for required in (b"CPU engine=fex purpose=win32-process", b"D3DDEMO device TnL HAL",
                         b"NEO98 Vulkan direct presentation"):
            assert required in log, required
        for error in (b"FAULT BOX", b"CRASHREPORT", b"NEO98 HOST failed", b"Vulkan presentation falls back"):
            assert error not in log, error
        stats = graphics.statistics_for(log, args.seconds)
        graphics.check_scene(log, shot)
        stats["picture"] = (1024, 768)
        assert len(samples) >= 4
        stats.update(seconds=args.seconds, max_rss_mib=max(s[1] for s in samples),
                     start_rss_mib=statistics.median(s[1] for s in samples[:5]),
                     end_rss_mib=statistics.median(s[1] for s in samples[-5:]),
                     cpu_percent=round(100 * (samples[-1][2] - samples[0][2]) /
                                       (samples[-1][0] - samples[0][0]), 1))
        shot.replace(args.output / "end.png")
        (args.output / "display.frames").write_bytes(b"\n".join(
            s for s in log.splitlines() if s.startswith((b"NEO98 DISPLAY us=", b"NEO98 Vulkan direct",
                    b"OutputDebugString D3DDEMO ", b"NEO98 FRAMES "))) + b"\n")
        print(stats)
        stats["samples_s_rss_mib_cpu_s"] = samples
        (args.output / "results.json").write_text(json.dumps(stats, indent=2) + "\n")
        assert stats["fps"] >= args.min_fps


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("--output", type=Path, default=ROOT / "build/check/soak")
    parser.add_argument("--seconds", type=int, default=600)
    parser.add_argument("--min-fps", type=float, default=58)
    args = parser.parse_args()
    if args.seconds < 30:
        parser.error("--seconds must be at least 30")
    run(args)
