#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Check the Direct3D 1/2/3 and 7 fixtures and compare every image across CPUs."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment

MODES = (("COMPAT", "one", 1, 1), ("COMPAT", "hal", 9, 11), ("COMPAT", "rgb", 9, 11),
         ("D3DHAL", "hal", 44, 154), ("D3DHAL", "tnl", 44, 154))


def check(directory, scenes, samples):
    text = (directory / "RESULT.TXT").read_text(encoding="ascii")
    assert text.endswith(f"D3D scenes={scenes} wrong=0\n") and "WRONG" not in text
    assert len(re.findall(r"^PIXEL ", text, re.M)) == samples
    images = {}
    for title, w, h in re.findall(r"^SHOT ([A-Za-z0-9_]+) (\d+)x(\d+)$", text, re.M):
        name = title.upper() + ".PPM"
        frame = (directory / name).read_bytes()
        magic, size, limit, rgb = frame.split(b"\n", 3)
        assert (magic, size, limit) == (b"P6", f"{w} {h}".encode(), b"255")
        assert len(rgb) == int(w) * int(h) * 3 and name not in images
        images[name] = hashlib.sha256(frame).hexdigest()
    assert len(images) == scenes
    return images


def run(args):
    binary = args.binary.resolve(strict=True)
    args.output.mkdir(parents=True, exist_ok=True)
    subprocess.run(["bash", "arm64-linux/build-scenes.sh"], cwd=ROOT, check=True)
    results = {}
    for engine in ("fex", "unicorn"):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
            base = Path(tmp)
            volume = base / "win98"
            clone(args.root.resolve(), volume)
            folder = volume / "D3DCHECK"
            folder.mkdir()
            env = dict(environment(volume, engine), NEO98_GPU="vulkan", SDL_VIDEODRIVER="x11",
                       NEO98_APP_MODE="1", NEO98_PRESENT_STATS="1")
            for name, mode, scenes, samples in MODES:
                tag = name + "-" + mode
                report = base / tag
                report.mkdir()
                exe = name + ".EXE"
                shutil.copyfile(ROOT / "build/check/scenes" / exe, folder / exe)
                command = [binary, "--drive-c", volume, "--drive", "E=" + str(report), "--offline",
                           "--no-microphone", "--no-seamless", "--crash-report-dir", base / "crashes",
                           "--time-limit", "60", "--exe", "C:\\D3DCHECK\\" + exe, "--command", exe + " " + mode]
                proc = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, timeout=100)
                log = proc.stdout
                assert not any(x in log for x in (b"FAULT BOX", b"CRASHREPORT", b"NEO98 HOST failed",
                                                 b"Vulkan presentation falls back"))
                assert proc.returncode == 0 and b"NEO98 HOST exited code=0 " in log, (engine, tag, proc.returncode)
                assert b"CPU engine=" + engine.encode() + b" purpose=win32-process" in log
                if name == "D3DHAL":
                    assert b"NEO98 Vulkan direct presentation" in log
                images = check(report, scenes, samples)
                if engine == "fex":
                    results[tag] = {"scenes": scenes, "pixel_samples": samples, "sha256": images}
                else:
                    expected = results[tag]["sha256"]
                    assert images == expected, (tag, [k for k in images if expected.get(k) != images[k]])
                print(f"{engine} {tag} OK, {scenes} scenes, {samples} pixel samples", flush=True)
    (args.output / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    print(sum(case["scenes"] for case in results.values()), "frame files identical across FEX and Unicorn")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--binary", type=Path, default=ROOT / "neo98-arm64")
    parser.add_argument("--output", type=Path, default=ROOT / "build/check/scenes")
    run(parser.parse_args())
