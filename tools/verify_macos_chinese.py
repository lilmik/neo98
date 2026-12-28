#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify an installed Simplified Chinese Windows 98 SE on Apple Silicon.

All Windows programs run offline on a disposable clone. The graphics report
counts SDL presentation calls, not physical monitor refreshes.
"""
from __future__ import annotations

import argparse
import contextlib
import os
from pathlib import Path
import re
import runpy
import shlex
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "arm64-linux"), str(ROOT)]
import neo98
import win98_c


def check(condition, what):
    if not condition:
        raise RuntimeError(what)


def compile_native(out):
    common = ["clang++", "-std=c++17", "-O2", "-DNEO98_RUNTIME_CONTENT", "-Wl,-dead_strip"]
    def freetype(flag):
        return shlex.split(subprocess.check_output(["pkg-config", flag, "freetype2"], text=True))

    def build(name, args, sources=()):
        objects = [f"src/{source}.cpp" for source in sources]
        subprocess.run(common + args + objects + ["-o", out / name], cwd=ROOT, check=True)
    build("test-chinese", [*freetype("--cflags"), "arm64-linux/test-chinese.cpp", *freetype("--libs")],
          ["win98_nls", "dialog_template", "gdi_font_catalog", "dib_text", "dibeng", "win98_rect"])
    build("test-code-page-import", ["tools/test_code_page_import.cpp"])
    build("test-chinese-paths", ["-DNEO98_NO_REGISTRY_IMAGE", "-Ibuild/generated",
                                 "arm64-linux/test-chinese-paths.cpp"],
          ["files", "registry", "volume", "system_tree", "registry_persist", "config_manager", "text_edit"])


def compile_graphics(out):
    common = ["i686-w64-mingw32-gcc", "-O2", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
              "-nostdlib", "-Wl,-e,_mainCRTStartup", "-Wl,--enable-stdcall-fixup", "-mwindows"]
    for name, args in scenes().items():
        subprocess.run(common + args + ["-luser32", "-lgdi32", "-lkernel32", "-lmsvcrt",
                                        "-o", out / (name + ".EXE")], cwd=ROOT, check=True)


def scenes():
    tests = {f"STAR{depth}": [f"-DDEPTH={depth}", "arm64-linux/ddraw-scroll.c", "-lddraw", "-ldxguid"]
             for depth in (8, 16, 32)}
    tests["PYRAMID"] = ["-DINTERACTIVE", "-DTEXTURED", "tools/gl_pyramid_fixture.c", "-lopengl32"]
    tests["GLIDE"] = ["-DINTERACTIVE", "-DMOVING", "tools/glide_fixture.c"]
    return tests


@contextlib.contextmanager
def private_drive(source):
    check(win98_c.ready(source) and win98_c.journal(source).is_file(), f"Incomplete installation at {source}")
    check(win98_c.ansi_codec(source) == "cp936", "This check needs Windows 98 SE Simplified Chinese")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="check-zh-") as temp:
        target = Path(temp) / "C"
        subprocess.run(["cp", "-cR", source, target], check=True)
        shutil.copyfile(win98_c.journal(source), win98_c.journal(target))
        yield target


def launch(binary, drive, out, name, program, script="", *, cpu="fex", visible=False, extra=(), timeout=40):
    working = drive.parent
    env = {k: v for k, v in os.environ.items() if not k.startswith(("NEO98_", "SDL_"))}
    env.update(HOME=str(working), NEO98_WIN98_ROOT=str(drive), NEO98_LANGUAGE="zh-Hans",
               NEO98_SETTINGS_DIR=str(working / "settings"), NEO98_LOG_DIR=str(working / "logs"),
               NEO98_LOG_TO_FILE="0", NEO98_HOST_PASTEBOARD="unique", NEO98_TRACE_CPU="1",
               NEO98_CPU=cpu, NEO98_HOST_DEADLINE=str(timeout), SDL_AUDIODRIVER="dummy")
    if not visible:
        env["SDL_VIDEODRIVER"] = "dummy"
    if script:
        env["NEO98_HOST_INPUT"] = script
    if program in scenes():
        env.update(NEO98_FRAME_TIMES="1", NEO98_HOST_STATS="1", NEO98_METAL_STATS="1")
    guest = "C:\\" + (program if program.endswith(".EXE") else program + ".EXE")
    command = [binary, "-", r"C:\WINDOWS\FONTS\VGAFIX.FON", "--exe", guest, "--quiet",
               "--drive-c", drive, "--system-tree", drive, "--registry", win98_c.journal(drive),
               "--offline", "--no-microphone", *extra]
    path = out / (name + ".log")
    with path.open("wb") as log:
        code = subprocess.run(command, cwd=working, env=env, stdout=log, stderr=subprocess.STDOUT,
                              timeout=timeout + 20).returncode
    data = path.read_bytes()
    check(code == 0 and b"code page 936, SimSun loaded" in data, f"{name} host exit {code}, see {path}")
    check(f"CPU engine={cpu} purpose=win32-process".encode() in data, f"No {cpu} process, see {path}")
    for error in (b"FAULT BOX", b"CRASHREPORT", b"NEO98 HOST failed", b"Guest startup failed",
                  b"SCROLL error", b"EXCEPTION c0000005"):
        check(error not in data, f"{name} reported {error!r}, see {path}")
    return data


def install_fixture(drive, file):
    with (drive / file.name).open("xb") as dest:
        dest.write(file.read_bytes())


def guest_io(args, drive):
    report = drive / "ZHSTEST.BIN"
    install_fixture(drive, args.out / "ZHSTEST.EXE")
    for cpu in ("fex", "unicorn"):
        results = []
        for trial in range(args.loops):
            check(not report.exists(), f"Unexpected guest file {report.name}")
            name = f"io-{cpu}-{trial}"
            log = launch(args.binary, drive, args.out, name, "ZHSTEST", cpu=cpu)
            check(b"NEO98 HOST exited code=0 " in log and report.is_file(), f"See {args.out / name}.log")
            frequency, *times = struct.unpack("<10Q", report.read_bytes())
            report.unlink()
            results.append([16 * frequency / (times[i + 1] - times[i]) for i in (0, 1, 3, 4, 6, 7)])
        for i, size in enumerate((512, 4096, 65536)):
            write, read = [statistics.median(row[j] for row in results) for j in (2 * i, 2 * i + 1)]
            print(f"{cpu:7} {size:5} bytes   write {write:8.1f} MiB/s   read {read:8.1f} MiB/s", flush=True)


def desktop(args, drive):
    def test(name, exe, steps, extra=()):
        shot = args.out / (name + ".ppm")
        shot.unlink(missing_ok=True)
        log = launch(args.binary, drive, args.out, name, "WINDOWS\\" + exe,
                     steps.replace("{shot}", str(shot)), extra=extra)
        check(shot.exists(), f"Missing {shot}. Inspect {args.out / name}.log")
        subprocess.run(["sips", "-s", "format", "png", shot, "--out", shot.with_suffix(".png")],
                       stdout=subprocess.DEVNULL, check=True)
        return log

    explorer = test("desktop", "EXPLORER", "0:wait=Shell_TrayWnd;2:tops=1;3:shot={shot};4:menu=quit")
    check(b"Shell_TrayWnd" in explorer, "No Explorer taskbar")
    print("Explorer desktop opened", flush=True)
    calc = test("calculator", "CALC", "0:wait=SciCalc;0.7:key=33;1:key=37;1.3:key=6b;1.6:key=35;"
                "1.9:key=0d;2.4:tops=2;2.8:shot={shot};3.5:menu=quit")
    check(b"class=Static title=42." in calc, "Calculator did not show 42")
    print("Calculator 37 + 5 = 42", flush=True)

    text = "简体中文98"
    dest = drive / "中文验证.txt"
    check(not dest.exists(), "Choose a test drive without the Notepad fixture")
    for name in ("notepad", "reopen"):
        dump = drive.parent / (name + ".txt")
        reopen = name == "reopen"
        pre = "" if reopen else "0.7:commit=简体中文;1.2:type=98;"
        post = ("4:menu=quit" if reopen else "3.8:ctrl=53;4:wait=#32770;4.4:ctrl=41;4.8:type=C:\\;"
                "5.1:commit=中文验证;5.5:type=.txt;6:key=0d;8:tops=1;9:menu=quit")
        test(name, "NOTEPAD", "0:wait=Notepad;" + pre + "1.6:tops=2;2:shot={shot};"
             f"2.3:ctrl=41;2.6:ctrl=43;3.3:pbdump={dump};" + post,
             ["--command", r"NOTEPAD.EXE C:\中文验证.txt"] if reopen else [])
        check(dest.is_file() and dest.read_bytes() == text.encode("gbk"), f"{name} failed to save CP936 text")
        check(dump.is_file() and "text " + text.encode().hex() in dump.read_text().lower(),
              f"{name} clipboard mismatch")
        print(f"{name} GBK text, filename and clipboard passed", flush=True)


def graphics(args, drive):
    for scene in args.scene or scenes():
        install_fixture(drive, args.out / (scene + ".EXE"))
        name = scene.lower()
        shot = args.out / (name + ".ppm")
        shot.unlink(missing_ok=True)
        log = launch(args.binary, drive, args.out, name, scene,
                     f"{args.seconds - 1}:shot={shot};{args.seconds}:menu=quit", visible=args.show,
                     extra=["--refresh-rate", str(args.hz)], timeout=args.seconds + 15)
        frames = [(int(us), int(hal), int(paced)) for us, hal, paced in
                  re.findall(rb"NEO98 DISPLAY us=(\d+) hal=(\d+) paced=(\d+)", log)
                  if 2_000_000 <= int(us) < (args.seconds - 1) * 1_000_000]
        check(len(frames) > 1 and shot.is_file(), f"No presentation data for {scene}")
        duration = (frames[-1][0] - frames[0][0]) / 1e6
        intervals = [(b[0] - a[0]) / 1000 for a, b in zip(frames, frames[1:])]
        p95 = statistics.quantiles(intervals, n=20, method="inclusive")[-1]
        print(f"{scene:8} SDL {len(intervals) / duration:5.1f}/s   p95 {p95:5.1f} ms   "
              f"HAL {(frames[-1][1] - frames[0][1]) / duration:.1f}/s   "
              f"paced {(frames[-1][2] - frames[0][2]) / duration:.1f}/s", flush=True)
        subprocess.run(["sips", "-s", "format", "png", shot, "--out", shot.with_suffix(".png")],
                       stdout=subprocess.DEVNULL, check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--drive", type=Path, default=Path.home() / "Neo98/C")
    p.add_argument("--binary", type=Path, default=ROOT / "build/native-app/neo98-host")
    p.add_argument("--out", type=Path, default=ROOT / "build/mac-zh-check")
    p.add_argument("--only", choices=["native", "io", "desktop", "graphics"])
    p.add_argument("--loops", type=int, default=3)
    p.add_argument("--seconds", type=int, default=9)
    p.add_argument("--hz", type=int, default=60)
    p.add_argument("--scene", choices=list(scenes()), action="append")
    p.add_argument("--show", action="store_true", help="measure in a visible SDL window")
    p.add_argument("--compile-only", action="store_true")
    args = p.parse_args()
    if args.loops < 1 or args.seconds < 5 or args.hz < 1:
        p.error("use at least one loop, five seconds and a positive refresh rate")
    os.umask(0o077)
    args.out = args.out.resolve()
    args.drive = args.drive.resolve()
    args.binary = args.binary.resolve()
    if args.out == args.drive or args.drive in args.out.parents:
        p.error("keep test outputs outside the Windows installation")
    args.out.mkdir(parents=True, exist_ok=True)
    os.environ["PATH"] = neo98.tool_environment()["PATH"]
    selected = [args.only] if args.only else ["native", "io", "desktop", "graphics"]
    if "native" in selected:
        compile_native(args.out)
    if "io" in selected:
        runpy.run_path(str(ROOT / "arm64-linux/verify-guest.py"))["build"](args.out)
    if "graphics" in selected:
        compile_graphics(args.out)
    if args.compile_only:
        return
    for suite in selected:
        with private_drive(args.drive) as drive:
            if suite == "native":
                with tempfile.TemporaryDirectory(dir=drive.parent) as scratch:
                    subprocess.run([args.out / "test-chinese", drive], check=True)
                    subprocess.run([args.out / "test-chinese-paths", drive, scratch], check=True)
                    subprocess.run([args.out / "test-code-page-import"], check=True)
            else:
                {"io": guest_io, "desktop": desktop, "graphics": graphics}[suite](args, drive)


if __name__ == "__main__":
    main()
