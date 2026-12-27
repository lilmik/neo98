#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise UTF-8 command lines and a saved game machine without a drive override."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from guest_drive import ROOT, clone, environment


def run(args):
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        base = Path(tmp)
        volume = base / "测试磁盘 C"
        clone(args.root.resolve(), volume)
        env = dict(environment(volume, "fex"), NEO98_APP_MODE="1", NEO98_GPU="software")
        env.pop("NEO98_WIN98_ROOT")
        env.pop("NEO98_LOG_TO_FILE", None)
        config = base / "config/neo98"
        config.mkdir()
        (config / "machine-path").write_text(str(volume) + "\n")
        (config / "settings.ini").write_text("seamless = 0\nonline = 0\naudio.microphone = 0\n")
        program = args.binary.resolve(strict=True)
        app = volume / "中文 软件"
        app.mkdir()
        # Include a DBCS character with a backslash as its trail byte.
        leaf = "编辑器" + b"\x81\x5c".decode("gbk") + ".EXE"
        shutil.copyfile(volume / "WINDOWS/NOTEPAD.EXE", app / leaf)
        name = "阅读测试"
        path = "C:\\中文 软件\\" + leaf
        content = "中文命令行 Neo98"
        (app / "测试.txt").write_bytes(content.encode("gbk"))
        common = ["--offline", "--no-microphone", "--no-seamless",
                  "--crash-report-dir", base / "crashes", "--time-limit", "25"]

        def launch(*options, steps="", target=program):
            child = dict(env)
            if steps:
                child["NEO98_HOST_INPUT"] = steps
            proc = subprocess.run([target, *options], cwd=base, env=child, timeout=95,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            log = proc.stdout
            assert proc.returncode == 0, (str(options[0]), proc.returncode, log[-360:])
            assert not any(s in log for s in (b"FAULT BOX", b"CRASHREPORT", b"NEO98 HOST failed"))
            return log

        def copy(stem, offset):
            return (f"{offset}:ctrl=41;{offset+0.5}:ctrl=43;"
                    f"{offset+1}:pbdump={base}/{stem};")

        launch("--exe", path, "--directory", "C:\\中文 软件", "--command", f'"{path}" "测试.txt"',
               *common, steps="0:wait=Notepad;" + copy("direct", 1) + "3:menu=quit")
        assert (base / "direct").read_text() == content
        print("UTF-8 --exe, --directory, --command OK", flush=True)
        log = launch("--game-machine-create", path, "--game-machine-name", name,
                     "--game-machine-arguments", '"测试.txt"')
        folder = Path(re.search(rb" folder=(.+)$", log, re.M)[1].decode())
        assert folder.resolve().is_relative_to(base)
        assert path.encode() in launch("--game-machine-list")
        link = folder / "neo98-host"
        assert link.resolve() == program
        assert (folder / (name + ".desktop")).is_file()
        log = launch("--game-machine", folder, *common, target=link,
                     steps="0:wait=Notepad;" + copy("first", 1) +
                     "3:commit=保存Neo98进度;" + copy("written", 4) +
                     "6:menu=state-save,中文存档;9:menu=quit")
        assert (base / "first").read_text() == content
        assert (base / "written").read_text() == "保存Neo98进度", (base / "written").read_text()
        assert b"state saved id=" in log
        states = launch("--game-machine-states", name)
        saved = next(row for row in states.splitlines() if "中文存档".encode() in row)
        assert b"usable=1" in saved and b"damaged=0" in saved
        entry = re.search(rb" id=(\S+)", saved)[1].decode()
        # A game machine pauses when restoration finishes. Append text after
        # resuming so a restored clipboard by itself cannot pass this check.
        log = launch("--game-machine", name, "--load-state", entry, *common,
                     steps="0:wait=Notepad;5:pause=0;5.5:key=23;6:commit=继续;" +
                     copy("resume", 7) + "9:menu=quit")
        assert b"state loaded id=" in log, [s[:220] for s in log.splitlines() if b"state " in s]
        assert (base / "resume").read_text() == "保存Neo98进度继续", (base / "resume").read_text()
        assert (app / "测试.txt").read_bytes() == content.encode("gbk")
        print("Chinese game-machine name, launcher, state list, restart, clipboard and untouched base OK")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--binary", type=Path, default=ROOT / "neo98-arm64")
    run(parser.parse_args())
