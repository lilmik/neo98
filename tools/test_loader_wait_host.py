#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise FreeLibrary while a worker is inside a DLL export.

Builds the EXE and DLL from loader_wait_fixture.c under build/loader-wait.
Pass an explicit private Win98 system tree to run it in the guest. --clean
selects the control ordering where the worker returns before FreeLibrary.
"""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "tools")]
import neo98  # noqa: E402


def build(out: Path) -> tuple[Path, Path]:
    compiler = shutil.which("i686-w64-mingw32-gcc")
    if not compiler:
        raise RuntimeError("needs i686-w64-mingw32-gcc")
    out.mkdir(parents=True, exist_ok=True)
    source = ROOT / "tools/loader_wait_fixture.c"
    dll = out / "LOADERWAIT.DLL"
    exe = out / "LOADER_WAIT.EXE"
    env = neo98.tool_environment()
    common = [compiler, str(source), "-O1", "-nostartfiles"]
    subprocess.run([*common, "-DBUILD_DLL", "-shared", "-Wl,--entry,_DllMain@12",
                    "-Wl,--kill-at", "-Wl,--image-base,0xb3000000", "-lkernel32",
                    "-o", str(dll)], cwd=ROOT, env=env, check=True)
    subprocess.run([*common, "-Wl,-e,_mainCRTStartup", "-mwindows", "-lkernel32",
                    "-o", str(exe)], cwd=ROOT, env=env, check=True)
    return exe, dll


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path, default=ROOT / "build/native-app/neo98-host")
    parser.add_argument("--system-tree", type=Path,
                        help="explicit Win98 system tree mounted by the host")
    parser.add_argument("--font", type=Path,
                        default=ROOT / "build/generated/notepad-fixedsys.fnt")
    parser.add_argument("--clean", action="store_true",
                        help="release the worker before FreeLibrary")
    parser.add_argument("--build-only", action="store_true",
                        help="compile both PE images and validate the DLL base")
    args = parser.parse_args()

    out = ROOT / "build/loader-wait"
    try:
        exe, dll = build(out)
    except (RuntimeError, subprocess.CalledProcessError) as error:
        print(f"LOADER WAIT BUILD FAIL: {error}")
        return 1

    # Read the PE optional header directly so this check does not need pefile.
    image = dll.read_bytes()
    if image[:2] != b"MZ":
        print("LOADER WAIT BUILD FAIL: DLL is not a PE image")
        return 1
    pe_offset = int.from_bytes(image[0x3c:0x40], "little")
    if image[pe_offset:pe_offset + 4] != b"PE\0\0":
        print("LOADER WAIT BUILD FAIL: missing PE signature")
        return 1
    optional = pe_offset + 24
    image_base = int.from_bytes(image[optional + 28:optional + 32], "little")
    if image_base != 0xB3000000:
        print(f"LOADER WAIT BUILD FAIL: DLL image base is 0x{image_base:08x}")
        return 1
    print(f"built {exe} and {dll} with DLL image base 0x{image_base:08x}")
    if args.build_only:
        print("LOADER WAIT BUILD PASS")
        return 0
    if not args.system_tree:
        print("LOADER WAIT SKIP: pass --system-tree for guest execution, or --build-only")
        return 77
    if not args.system_tree.is_dir():
        print(f"LOADER WAIT FAIL: system tree not found at {args.system_tree}")
        return 1
    if not args.host.is_file():
        print(f"LOADER WAIT FAIL: host not found at {args.host}")
        return 1
    if not args.font.is_file():
        print(f"LOADER WAIT FAIL: font not found at {args.font}")
        return 1

    drive = out / "drive-c"
    drive.mkdir(parents=True, exist_ok=True)
    shutil.copy2(exe, drive / exe.name)
    shutil.copy2(dll, drive / dll.name)
    result_file = drive / "LOADER_WAIT.TXT"
    result_file.unlink(missing_ok=True)

    env = neo98.tool_environment()
    env.update(SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               NEO98_HOST_INPUT="", NEO98_HOST_DEADLINE="30",
               NEO98_SETTINGS_DIR=str(out / "settings"), NEO98_LOG_DIR=str(out / "logs"))
    command = [str(args.host.resolve()), "-", str(args.font.resolve()),
               "--system-tree", str(args.system_tree.resolve()),
               "--exe", "C:\\LOADER_WAIT.EXE", "--drive-c", str(drive),
               "--no-registry-file", "--quiet"]
    if args.clean:
        command += ["--command", "C:\\LOADER_WAIT.EXE /clean"]
    try:
        completed = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True, errors="replace", timeout=90)
    except subprocess.TimeoutExpired as error:
        print("LOADER WAIT FAIL: host timed out")
        if error.stdout:
            print(error.stdout[-2000:])
        return 1
    (out / "host.log").write_text(completed.stdout)
    guest_result = result_file.read_text(errors="replace") if result_file.is_file() else "(missing result file)"
    if completed.returncode or "NEO98 HOST exited code=0" not in completed.stdout or not guest_result.startswith("PASS "):
        print("LOADER WAIT FAIL")
        print("guest result:", guest_result.strip())
        print(completed.stdout[-2400:])
        return 1
    mode = "clean" if args.clean else "active-call"
    print(f"LOADER WAIT PASS ({mode}): {guest_result.strip()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
