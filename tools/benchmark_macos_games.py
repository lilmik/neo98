#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run existing x86 games and benchmarks on separate offline macOS drive clones.

No game, Windows file or DirectX package is fetched. See docs/MACOS-GAMES-ZH-CN.md
for the inputs. Keep logs and screenshots private, including the guest's paths.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import statistics
import struct
import subprocess
import time

import verify_macos_chinese as verify
import win98_folder

ROOT = Path(__file__).resolve().parents[1]
QUAKE = "-nomouse -nojoy -nosound -nocdaudio -nolan -condebug"
HD_MODES = ("1920x1080", "2560x1440")
CASES = {
    # Directory in --games, executable, arguments, desktop, default duration.
    "demo3d": ("NEODEMO", "DEMO3D.EXE", "1024x768 32 detail=2", "1024x768", 16),
    "mark2000": ("MARK2000", "3DMark2000.exe", "", "1024x768", 480),
    "winquake": ("QUAKE", "WINQUAKE.EXE", "-startwindowed -dibonly -nowindirect -nodirectdraw "
                 f"-novesa {QUAKE} +vid_mode 1 +timedemo demo1", "800x600", 22),
    "glquake": ("GLQ", "GLQUAKE.EXE", f"-window -width 640 -height 480 {QUAKE} +timedemo demo1",
                "800x600", 24),
    "billardgl": ("POOL", "BillardGL.exe", "", "800x600", 31),
    "openttd": ("OTTD", "openttd.exe", "-m null -s null -r 800x560 -c NEO98.CFG -g -G 1827",
                "800x600", 29),
}
FRAME = re.compile(rb"NEO98 DISPLAY us=(\d+) hal=(\d+) paced=(\d+)(?: changed=(-?\d+))?")
TIMED = re.compile(rb"(\d+) frames\s+([\d.]+) seconds\s+([\d.]+) fps")


def frame_stats(log, start, end):
    """Use the Linux soak's inclusive quantiles. Keep stalls and repeated frames."""
    frames = [tuple(int(x) if x else -1 for x in event) for event in FRAME.findall(log)
              if start * 1e6 <= int(event[0]) < end * 1e6]
    if len(frames) < 3:
        # Upstream 0.2.39 does not emit NEO98 DISPLAY records.
        return None
    dt = [(b[0] - a[0]) / 1000 for a, b in zip(frames, frames[1:])]
    if min(dt) < 0 or sum(dt) <= 0:
        raise ValueError("Non-monotonic display timestamps")
    q = statistics.quantiles(dt, n=100, method="inclusive")
    elapsed = (frames[-1][0] - frames[0][0]) / 1e6
    result = dict(first_s=frames[0][0] / 1e6, last_s=frames[-1][0] / 1e6, intervals=len(dt),
                  sdl_fps=round(len(dt) / elapsed, 3), p50_ms=round(q[49], 3),
                  p95_ms=round(q[94], 3), p99_ms=round(q[98], 3), max_ms=max(dt),
                  over_25_ms=sum(t > 25 for t in dt))
    if all(f[3] in (0, 1) for f in frames[1:]):
        result["changed_fps"] = round(sum(f[3] for f in frames[1:]) / elapsed, 3)
    return result


def timedemo(raw):
    scores = TIMED.findall(raw)
    if not scores:
        raise ValueError("No completed Quake timedemo")
    frames, seconds, fps = scores[-1]
    return dict(frames=int(frames), seconds=float(seconds), fps=float(fps))


def mark_score(data):
    # Read the numeric label aligned with "3D marks" on the final dialog.
    # Font metrics and the width of the number differ with the system locale.
    scores = set()
    for section in data.split(b"NEO98 HOST tops foreground=")[1:]:
        if b"title=3DMark2000 Overall Score" not in section:
            continue
        labels = re.findall(rb"NEO98 HOST child [^\n]*visible=1 frame=\d+,(\d+),\d+,(\d+) "
                            rb"[^\n]*class=Static title=([^\r\n]*)", section)
        rows = {(y, bottom) for y, bottom, value in labels if value.strip() == b"3D marks"}
        scores.update(int(value) for y, bottom, value in labels if (y, bottom) in rows and value.strip().isdigit())
    if len(scores) != 1:
        raise ValueError("Missing or ambiguous 3DMark2000 score. Check result.png")
    return scores.pop()


def mark_settings(resolution):
    """Select a custom project in 3DMark2000 1.1 on the Chinese desktop."""
    width, height = map(int, resolution.split("x"))

    def center(x, y):
        return f"{width // 2 + x},{height // 2 + y}"

    # The settings dialog is centred. The main window stays at the origin.
    # Position the combo boxes with Home/End to avoid saved selections.
    return ["1:wait=#32770|3DMark2000", "2:click=" + center(-30, -12),
            "3.6:click=516,216", "4.2:wait=#32770|Display and CPU Settings",
            "4.7:click=" + center(30, 45), "5.0:key=24", "5.3:key=28", "5.6:key=0d",
            "6:click=" + center(30, -64), "6.3:key=23", "6.6:key=26", "6.9:key=0d",
            "7.4:click=" + center(-118, 47), "7.7:key=24", "8:key=0d", "8.6:tops=2",
            "9:click=" + center(18, 185), "10.4:tops=2", "11.5:click=421,407",
            "17:tops=1", "24:tops=1"]


def check_mode(case, data, resolution):
    """Reject a different render mode even if the desktop or dialog matched."""
    width, height = resolution.encode().split(b"x")
    title = b"3DMark - Display Window" if case == "mark2000" else b"NEO98 Direct3D Demo"
    windows = re.findall(rb"NEO98 HOST top [^\n]*visible=1 frame=0,0,(\d+),(\d+) [^\n]*title="
                         + re.escape(title) + rb"\r?$", data, re.MULTILINE)
    if set(windows) != {(width, height)}:
        raise ValueError(f"Cannot verify {case} at {resolution}. Check guest Direct3D 7 mode support")
    if case == "mark2000":
        required = {width + b" * " + height + b", 32 bit color, 32 bit textures",
                    b"Double Frame Buffer", b"16-bit", b"D3D Hardware T&&L optimizations"}
        dialogs = data.split(b"NEO98 HOST tops foreground=")
        if b"MessageBox caption=3DMark Error" in data or not any(
                required.issubset({title.strip() for title in re.findall(
                    rb"NEO98 HOST child [^\n]*visible=1 [^\n]*class=Static title=([^\n]*)", section)})
                for section in dialogs):
            raise ValueError(f"Cannot verify the 3DMark2000 custom project at {resolution}")


def inputs(case, seconds, out, resolution=None):
    def shot(at, name):
        return f"{at}:shot={out / (name + '.ppm')}"

    if case == "mark2000":
        # Keep default and explicit custom scores separate.
        # A wait in the host interpreter lasts up to 240 seconds. Give the
        # first tests time to run before waiting for the score window.
        check = max(16, seconds - 240)
        steps = (mark_settings(resolution) if resolution else
                 ["1:wait=#32770|3DMark2000", shot(2, "welcome"), "3:click=480,421", "12:tops=1"])
        check = max(check, 25) if resolution else check
        steps += [f"{check}:wait=#32770|3DMark2000 Overall Score", f"{check + 1}:tops=2", shot(check + 2, "result")]
        seconds = check + 8
    elif case == "billardgl":
        steps = ["0:wait=GLUT", "3:click=405,310", "5:move=398,270", "5.5:click=398,270",
                 shot(8, "table"), "9:key=20", "11:keydown=20", "12.3:keyup=20",
                 shot(19, "after"), "21:keydown=27", "26:keyup=27", shot(29, "camera")]
    elif case == "openttd":
        steps = ["0:wait=OTTD", "6:key=1b", shot(9, "map")]
        for i, key in enumerate(("27", "25", "28", "26", "27", "25", "28", "26")):
            t = 10 + i * 2
            steps += [f"{t}:keydown={key}", f"{t + 1.5}:keyup={key}"]
        steps += [shot(27, "end")]
    elif case == "demo3d":
        # The host synchronously writes a PPM. Keep that stall outside the sample.
        steps = (["4:tops=1"] if resolution else []) + [shot(seconds + .05, "end")]
        seconds += .25
    else:
        steps = [shot(seconds - 1, "end")]
    return ";".join([*steps, f"{seconds}:menu=quit"])


def prepare(case, games, drive):
    directory, exe, _, _, _ = CASES[case]
    target = drive / ("Program Files/MadOnion.com/3DMark2000" if case == "mark2000" else directory)
    if not target.resolve().is_relative_to(drive.resolve()) or target.is_symlink():
        raise ValueError("Unsafe path in guest drive")
    source = games / directory if games else None
    if source and (source / exe).is_file():
        if target.exists():
            raise ValueError(f"{directory} already installed. Use a clean copy or omit --games")
        if any(path.is_symlink() for path in source.rglob("*")):
            raise ValueError(f"Symlink in {directory}")
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(source, target)
    elif case == "demo3d" and not (target / exe).is_file():
        target.mkdir(exist_ok=True)
        shutil.copyfile(ROOT / "build/direct3d" / exe, target / exe)
    if not (target / exe).is_file():
        raise FileNotFoundError(f"Missing {directory}/{exe}")
    if case == "openttd":
        # Use a separate profile. The Win9x release's automatic fallback
        # rejects the installed Chinese family even when the file is readable.
        font = r"C:\WINDOWS\FONTS\SIMSUN.TTF"
        if not (drive / "WINDOWS/FONTS/SIMSUN.TTF").is_file():
            raise FileNotFoundError(font)
        with (target / "NEO98.CFG").open("x", encoding="ascii", newline="\r\n") as cfg:
            cfg.write("[misc]\nlanguage = simplified_chinese.lng\n")
            for role, size in (("small", 12), ("medium", 12), ("large", 16), ("mono", 12)):
                cfg.write(f"{role}_font = {font}\n{role}_size = {size}\n")
            cfg.write("sprite_cache_size_px = 32\ngraphicsset = OpenGFX\n"
                      "musicset = NoMusic\nsoundset = NoSound\n[game_creation]\nmap_x = 7\nmap_y = 7\n")
    if case.endswith("quake"):
        for p in target.rglob("*"):
            if p.name.lower() == "qconsole.log":
                p.unlink()  # Only inside the disposable clone.
    return target / exe


def western_control(clone):
    """Override only the disposable clone's ACP/OEMCP for unmodified 0.2.39."""
    marker = clone / ".neo98-ansi"
    journal = verify.win98_c.journal(clone)
    if journal.is_symlink() or not journal.read_bytes().startswith(win98_folder.JOURNAL_SIGNATURE):
        raise ValueError("Expected a private Neo98 registry journal")
    key = r"HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Control\Nls\Codepage"
    with journal.open("ab") as f:
        for name, value in (("ACP", b"1252\0"), ("OEMCP", b"437\0")):
            f.write(win98_folder.journal_record(3, key, name))
            f.write(struct.pack("<II", 1, len(value)) + value)
    marker.unlink()


def collect(command, work, env, out, timeout):
    samples = []
    started = time.monotonic()
    score_wait = "3DMark2000 Overall Score" in env.get("NEO98_HOST_INPUT", "")
    checked = 0
    with (out / "host.log").open("wb") as log:
        with subprocess.Popen(command, env=env, cwd=work, stdout=log, stderr=subprocess.STDOUT) as proc:
            try:
                while True:
                    try:
                        code = proc.wait(timeout=5)
                        break
                    except subprocess.TimeoutExpired:
                        elapsed = time.monotonic() - started
                        if elapsed > timeout:
                            raise
                        # A rejected D3D7 display mode leaves a modal error
                        # open instead of the score window. Fail promptly.
                        if score_wait:
                            with (out / "host.log").open("rb") as progress:
                                progress.seek(max(0, checked - 64))
                                if b"MessageBox caption=3DMark Error" in progress.read():
                                    raise RuntimeError(f"3DMark2000 could not start. Check Direct3D 7 support and {out / 'host.log'}")
                                checked = progress.tell()
                        rss = subprocess.run(["ps", "-p", str(proc.pid), "-o", "rss="],
                                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
                        if rss.stdout.strip().isdigit():
                            samples.append([round(elapsed, 2), round(int(rss.stdout) / 1024, 1)])
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()
    data = (out / "host.log").read_bytes()
    verify.check(code == 0 and b"NEO98 HOST menu-script quit ok" in data, f"Incomplete run in {out}")
    for error in (b"CRASHREPORT", b"NEO98 HOST failed", b"NEO98 HOST deadline ", b"timed out",
                  b"FAULT BOX", b"EXCEPTION c0000005", b"DP2 render target unusable"):
        verify.check(error not in data, f"{error!r} in {out}")
    return data, samples


def summarize(case, data, samples, target, seconds, out):
    stats = {}
    metal = re.findall(rb"^METAL (passes=\d+[^\r\n]*)", data, re.MULTILINE)
    if metal:
        stats["metal"] = {key.decode(): int(value) for key, value in re.findall(rb"(\w+)=(\d+)", metal[-1])}
    cpu = re.findall(rb"NEO98 HOST stats t=([\d.]+) .*?cpu=([\d.]+)", data)
    if len(cpu) > 1:
        elapsed = float(cpu[-1][0]) - float(cpu[0][0])
        if elapsed > 0:
            stats["cpu_percent"] = round(100 * (float(cpu[-1][1]) - float(cpu[0][1])) / elapsed, 1)
    if samples:
        stats["rss_samples_s_mib"] = samples
        stats["peak_rss_mib"] = max(x[1] for x in samples)
    window = (2, seconds)
    if case.endswith("quake"):
        console = next(p for p in target.rglob("*") if p.name.lower() == "qconsole.log")
        stats["timedemo"] = timedemo(console.read_bytes())
        verify.check(stats["timedemo"]["frames"] == 969, "Unexpected demo1 frame count")
        # A shared early interval, including software and unthrottled GL runs.
        # Do not count the console after the end of demo1.
        window = (2, min(5, stats["timedemo"]["seconds"]))
    elif case == "demo3d":
        for evidence in (b"D3DDEMO device TnL HAL", b"D3DDEMO floor DXT1", b"D3DDEMO cube map",
                         b"D3DDEMO bump map", b"triangles=18288"):
            verify.check(evidence in data, f"Missing {evidence!r}")
        report = [(float(f), int(n)) for f, n in re.findall(rb"D3DDEMO fps=([\d.]+) frame=(\d+)", data)]
        verify.check(len(report) > 4, "Missing DEMO3D guest data")
        stats["guest_fps_median"] = statistics.median(f for f, n in report[4:])
        stats["guest_last_frame"] = report[-1][1]
    elif case == "mark2000":
        verify.check(b"3DMark - Display Window" in data, "3DMark2000 did not start the benchmark")
        verify.check(b"title=3DMark2000 Overall Score" in data, "No 3DMark2000 score window")
        stats["marks"] = mark_score(data)
        return stats
    else:
        wait = re.search(rb"input wait=[^\n]+ reached after ([\d.]+) s", data)
        offset = float(wait[1]) if wait else 0
        start, end = (12.4, 18.9) if case == "billardgl" else (10, 25.5)
        window = (offset + start, offset + end)
    stats["window_s"] = window
    stats["display"] = frame_stats(data, *window)
    if stats["display"] and case == "demo3d":
        verify.check(stats["display"]["first_s"] < 2.15 and stats["display"]["last_s"] > seconds - .15,
                     "Incomplete DEMO3D frame data")
    return stats


def run(args, case, host, out):
    _, _, options, size, duration = CASES[case]
    if args.resolution:
        size = args.resolution
        if case == "demo3d":
            options = f"{size} 32 detail=2"
    seconds = args.seconds or duration
    out.mkdir(parents=True)
    with verify.private_drive(args.drive) as drive:
        if args.western_control:
            western_control(drive)
        binary = prepare(case, args.games, drive)
        guest = "C:\\" + str(binary.relative_to(drive)).replace("/", "\\")
        work = drive.parent
        env = {k: v for k, v in os.environ.items() if not k.startswith(("NEO98_", "SDL_"))}
        env.update(HOME=str(work), NEO98_WIN98_ROOT=str(drive), NEO98_LANGUAGE="zh-Hans", NEO98_CPU="fex",
                   NEO98_SETTINGS_DIR=str(work / "settings"), NEO98_LOG_DIR=str(work / "logs"),
                   NEO98_LOG_TO_FILE="0", NEO98_HOST_PASTEBOARD="unique", SDL_AUDIODRIVER="dummy",
                   NEO98_HOST_INPUT=inputs(case, seconds, out, args.resolution), NEO98_HOST_DEADLINE=str(seconds + 35),
                   NEO98_FRAME_TIMES="1", NEO98_HOST_STATS="1", NEO98_TRACE_CPU="1")
        if args.content:
            env["NEO98_FRAME_CONTENT"] = "1"
        if args.resolution:
            env["NEO98_METAL_STATS"] = "1"
        if args.uncapped:
            env["NEO98_UNCAPPED"] = "1"
        command = [host, "-", r"C:\WINDOWS\FONTS\VGAFIX.FON", "--exe", guest,
                   "--directory", guest.rsplit("\\", 1)[0], "--offline", "--no-microphone",
                   "--desktop", size, "--refresh-rate", "60", "--drive-c", drive, "--system-tree", drive,
                   "--registry", verify.win98_c.journal(drive), "--quiet"]
        if options:
            command.extend(["--command", (binary.name if case == "demo3d" else guest) + " " + options])
        data, samples = collect(command, work, env, out, seconds + 45)
        if args.resolution:
            check_mode(case, data, size)
        stats = summarize(case, data, samples, binary.parent, seconds, out)
        if args.resolution:
            stats["verified_resolution"] = size
            if case == "mark2000":
                stats["project"] = "custom, 32-bit color and textures, double buffering, Z16, hardware T&L"
        stats.update(case=case, budget_s=seconds, uncapped=args.uncapped, desktop=size, command=options,
                     code_page=1252 if args.western_control else 936,
                     exe_sha256=verify.win98_c.sha256(binary), host_sha256=verify.win98_c.sha256(host))
    for shot in out.glob("*.ppm"):
        subprocess.run(["sips", "-s", "format", "png", shot, "--out", shot.with_suffix(".png")],
                       stdout=subprocess.DEVNULL, check=True)
    expected = "result.png" if case == "mark2000" else "camera.png" if case == "billardgl" else "end.png"
    verify.check((out / expected).is_file(), f"Missing screenshot in {out}")
    (out / "results.json").write_text(json.dumps(stats, indent=2) + "\n")
    print(out.name, stats.get("marks") or stats.get("timedemo") or stats.get("display"),
          stats.get("guest_fps_median", ""), flush=True)


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cases", choices=CASES, nargs="+")
    parser.add_argument("--drive", type=Path, required=True, help="Installed Win98 SE (936) with sibling .registry")
    parser.add_argument("--host", type=Path, default=ROOT / "build/native-app/neo98-host")
    parser.add_argument("--compare", type=Path, help="Also run this reference binary. Alternate order each round")
    parser.add_argument("--games", type=Path, help="Local assets. By default use files already on the drive")
    parser.add_argument("--out", type=Path, required=True, help="New private directory for local results")
    parser.add_argument("--rounds", type=int, default=1)
    parser.add_argument("--seconds", type=int, help="DEMO3D duration or time budget for the 3DMark score window")
    parser.add_argument("--uncapped", action="store_true", help="Set upstream NEO98_UNCAPPED=1")
    parser.add_argument("--resolution", choices=HD_MODES,
                        help="DEMO3D or 3DMark2000 custom project. Requires a guest supporting the requested mode")
    parser.add_argument("--western-control", action="store_true",
                        help="Use ACP 1252 and OEMCP 437 on both clones for comparison to unmodified 0.2.39")
    parser.add_argument("--content", action="store_true", help="Compare pixels as well as counting submissions")
    args = parser.parse_args()
    if args.resolution and set(args.cases) - {"demo3d", "mark2000"}:
        parser.error("--resolution requires demo3d or mark2000")
    if args.rounds < 1 or len(set(args.cases)) != len(args.cases):
        parser.error("Use one or more rounds with distinct case names")
    if args.seconds is not None and (args.seconds < 16 or len(args.cases) != 1 or
                                     args.cases[0] not in ("demo3d", "mark2000")):
        parser.error("--seconds requires one demo3d or mark2000 case and a duration >= 16")
    if args.cases == ["mark2000"] and args.seconds is not None and args.seconds < 256:
        parser.error("--seconds must be at least 256 for mark2000")
    args.drive = args.drive.resolve(strict=True)
    args.out = args.out.resolve()
    if args.out.exists() or ";" in str(args.out) or args.out.is_relative_to(args.drive):
        parser.error("Use a new output directory outside the guest drive, without semicolons")
    hosts = [("host", args.host.resolve(strict=True))]
    if args.compare:
        hosts.insert(0, ("reference", args.compare.resolve(strict=True)))
    for n in range(1, args.rounds + 1):
        for case in args.cases:
            for name, binary in hosts:
                print(f"Round {n} {case} {name}", flush=True)
                run(args, case, binary, args.out / f"{case}-{n}-{name}")
        hosts.reverse()


if __name__ == "__main__":
    main()
