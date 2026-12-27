#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the scheduler and the heap using the upstream x86 test programs."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time

from guest_drive import ROOT, clone, environment

INPUTS = {
    "METADATA": "0:wait=#32770|Heap metadata ready;0:key=0d",
    "CAPTHR": "1:click=325,240",
    "CAPQUEUE": "1:click=85,50;1.4:click=325,240",
    "CAPFRONT": ("1:click=325,240;1.7:move=85,50;1.8:down=85,50;"
                 "2:move=205,145;2.1:move=325,240;2.2:up=325,240"),
}
CASES = ("THREAD", "CONTROLT", "CAPACITY", "ALLOC", "WINEVENT", *INPUTS)


def run(args):
    binary = args.binary.resolve(strict=True)
    subprocess.run(["bash", "arm64-linux/build-system.sh"], cwd=ROOT, check=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        base = Path(tmp)
        drive = base / "win98"
        clone(args.root.resolve(), drive)
        folder = drive / "CHECKSYS"
        folder.mkdir()
        for name in (args.only or CASES):
            exe = name + ".EXE"
            shutil.copyfile(ROOT / "build/check/system" / exe, folder / exe)
            for engine in args.cpu:
                env = dict(environment(drive, engine), NEO98_APP_MODE="1", NEO98_GPU="software")
                if name in INPUTS:
                    env["NEO98_HOST_INPUT"] = INPUTS[name]
                seconds = "12" if name in ("CAPTHR", "CAPQUEUE", "CAPFRONT", "WINEVENT") else "120"
                start = time.monotonic()
                result = subprocess.run([binary, "--drive-c", drive, "--offline", "--no-microphone",
                                         "--no-seamless", "--crash-report-dir", base / "crash",
                                         "--time-limit", seconds, "--exe", "C:\\CHECKSYS\\" + exe],
                                        cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, timeout=160)
                log = result.stdout
                status = re.search(rb"NEO98 HOST exited code=(\d+) ", log)
                assert result.returncode == 0 and status and status[1] == b"0", (
                    engine, name, result.returncode, status[1] if status else None)
                assert b"CPU engine=" + engine.encode() + b" purpose=win32-process" in log
                if name == "METADATA":
                    assert b"Heap metadata ready reached" in log
                assert b"FAULT BOX" not in log and b"CRASHREPORT" not in log
                print(f"{engine} {name} OK ({time.monotonic()-start:.2f} s)", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--binary", type=Path, default=ROOT / "neo98-arm64")
    parser.add_argument("--cpu", nargs="+", choices=("fex", "unicorn"), default=("fex", "unicorn"))
    parser.add_argument("--only", choices=CASES, nargs="+")
    run(parser.parse_args())
