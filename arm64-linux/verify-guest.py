#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the Windows API on private clones. Run after sourcing arm64-linux/env."""
import argparse
import os
import re
from pathlib import Path
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from guest_drive import clone, default_drive, environment
from gdi_wide_text_components import IMPORTS


def tool(name):
    return shutil.which(name) or shutil.which(f"{name}-19") or name


def build(directory):
    imports = {dll: entries.copy() for dll, entries in IMPORTS.items()}
    imports["KERNEL32"].update(CreateFileA=28, ReadFile=20, WriteFile=20, CloseHandle=4,
                                DeleteFileA=4, QueryPerformanceCounter=4, QueryPerformanceFrequency=4, GetACP=0,
                                GetFullPathNameA=16, GetShortPathNameA=12, GetLongPathNameA=12,
                                CreateThread=24, WaitForSingleObject=8, GetExitCodeThread=8, ResumeThread=4)
    imports.setdefault("USER32", {}).update(OemToCharBuffA=12, CharToOemBuffA=12, DrawTextA=20,
                                            GetKeyboardLayout=4)
    imports.setdefault("GDI32", {}).update(CreateFontIndirectA=4, GetTextMetricsA=8, GetCharWidthW=16)
    libs = []
    for dll, functions in imports.items():
        definition = directory / (dll + ".def")
        lib = directory / (dll + ".lib")
        definition.write_text(f"LIBRARY {dll}.DLL\nEXPORTS\n" + "".join(
            f"{name}@{size}\n" for name, size in functions.items()))
        subprocess.run([tool("llvm-dlltool"), "-m", "i386", "-k", "-d", definition, "-l", lib], check=True)
        libs.append(lib)
    obj = directory / "test.obj"
    exe = directory / "ZHSTEST.EXE"
    subprocess.run([tool("clang"), "--target=i686-pc-windows-msvc", "-O1", "-ffreestanding",
                    "-fno-builtin", "-fno-stack-protector", "-c", ROOT / "arm64-linux/guest-chinese.c",
                    "-o", obj], check=True)
    subprocess.run([tool("lld-link"), "/entry:mainCRTStartup", "/subsystem:console", "/timestamp:0",
                    "/nodefaultlib", "/machine:x86", "/out:" + str(exe), obj, *libs], check=True)
    return exe


def run(folder, cpu, loops, binary):
    report = folder / "ZHSTEST.BIN"
    measured = []
    for _ in range(loops):
        assert not report.exists()
        guest = subprocess.run([binary, "--drive-c", folder, "--offline", "--no-microphone",
                                "--no-seamless", "--time-limit", "40", "--exe", r"C:\ZHSTEST.EXE"],
                               cwd=ROOT, env=dict(environment(folder,cpu), NEO98_KEYMAP="US"), stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT, timeout=60)
        if guest.returncode or b"NEO98 HOST exited code=0 " not in guest.stdout or not report.exists():
            for line in guest.stdout.splitlines():
                if line.startswith((b"NEO98 Linux state=", b"CPU engine=", b"NEO98 HOST exited", b"NEO98 HOST failed")):
                    print(line[:145].decode(errors="replace"), file=sys.stderr)
            code = re.search(rb'NEO98 HOST exited code=(\d+)', guest.stdout)
            status = int(code[1]) if code else None
            raise RuntimeError(f"{cpu} host {guest.returncode}, guest {status}, see guest-chinese.c assertions")
        frequency, *times = struct.unpack("<10Q", report.read_bytes())
        report.unlink()
        measured.append([16 * frequency / (times[i+1] - times[i]) for i in (0,1,3,4,6,7)])
    print(f"{cpu} CP936 names, DrawText, TextOutW/ExtTextOutW, mixed text widths and file I/O passed")
    for i, block in enumerate((512,4096,65536)):
        write, read = (statistics.median(row[j] for row in measured) for j in (2*i,2*i+1))
        print(f"{block:5} bytes    write {write:8.1f} MiB/s    read {read:8.1f} MiB/s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, nargs="?", default=default_drive())
    parser.add_argument("--binary", type=Path, default=ROOT / "neo98-arm64")
    parser.add_argument("--loops", type=int, default=3)
    args = parser.parse_args()
    if args.loops < 1:
        parser.error("--loops must be positive")
    os.umask(0o077)
    print(f"16 MiB per transfer, median of {args.loops}. Includes close, uses the host page cache.", flush=True)
    with tempfile.TemporaryDirectory(dir=ROOT/"build") as tmp:
        base = Path(tmp)
        exe = build(base)
        for cpu in ("fex", "unicorn"):
            folder = base / cpu / "win98"
            folder.parent.mkdir()
            clone(args.root.resolve(), folder)
            with (folder / exe.name).open("xb") as out:
                out.write(exe.read_bytes())
            run(folder, cpu, args.loops, args.binary.resolve(strict=True))
