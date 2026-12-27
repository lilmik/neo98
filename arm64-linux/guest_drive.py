# SPDX-License-Identifier: GPL-2.0-or-later
"""Private Windows 98 test machines with a separate registry and host settings."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import win98_c


def default_drive():
    if os.environ.get("NEO98_WIN98_ROOT"):
        return Path(os.environ["NEO98_WIN98_ROOT"])
    config = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config") / "neo98/machine-path"
    if config.is_file():
        return Path(config.read_text().strip())
    return Path.home() / ".local/share/neo98/Machines/Windows98-CN"


def clone(source, folder):
    if not win98_c.ready(source) or win98_c.ansi_codec(source) != "cp936":
        raise RuntimeError("Expected an installed CP936 drive")
    if folder.exists() or win98_c.journal(folder).exists():
        raise FileExistsError(folder)
    subprocess.run(["cp", "-a", "--reflink=auto", source, folder], check=True)
    shutil.copyfile(win98_c.journal(source), win98_c.journal(folder))


def environment(folder, cpu):
    env = dict(os.environ, NEO98_CPU=cpu, NEO98_WIN98_ROOT=str(folder), NEO98_TRACE_CPU="1", NEO98_TEST_UNMAPPED="1",
               SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy", NEO98_CLIPBOARD="private")
    for key in ("NEO98_HOST_INPUT", "NEO98_HOST_MENU", "NEO98_TRACE_TEXT", "NEO98_SETUP_RUNNING",
                "NEO98_SETTINGS_FILE", "NEO98_SETTINGS_DIR", "NEO98_HOST_INPUT_ONCE", "NEO98_UNCAPPED"):
        env.pop(key, None)
    for key in ("CONFIG", "CACHE", "DATA", "STATE"):
        path = folder.parent / key.lower()
        path.mkdir(exist_ok=True)
        env[f"XDG_{key}_HOME"] = str(path)
    env["NEO98_LOG_DIR"] = str(folder.parent / "logs")
    return env
