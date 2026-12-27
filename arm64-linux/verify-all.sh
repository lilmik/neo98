#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Full local acceptance run. All guest writes go to disposable clones.
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
umask 077
ulimit -c 0
root=${1:-$(PYTHONPATH="arm64-linux:$PYTHONPATH" python3 -c 'from guest_drive import default_drive; print(default_drive())')}
iso=${2:-}
test -f "$root/NEODEMO/DEMO3D.EXE" || { echo "Expected a prepared Chinese drive with Neo98 demos." >&2; exit 1; }
test -n "$DISPLAY" || { echo "The real GPU checks require an X11 session." >&2; exit 1; }
test -x build/neo98-host && test -s build/neo98-host.layout || { echo "Run arm64-linux/rebuild.sh first." >&2; exit 1; }
out=build/check/acceptance
mkdir -p "$out"
exec 8>"$out/run.lock"
flock -n 8 || { echo "Acceptance is already running." >&2; exit 1; }
rm -f "$out/passed.tsv"
: >"$out/progress.tsv"
sha256sum build/neo98-host build/neo98-host.layout >"$out/host.sha256"
run_check() {
    local name=$1 start
    shift
    echo "[$(date +%T)] $name"
    start=$(date +%s)
    "$@" >"$out/$name.log" 2>&1 || { echo "Failed. See $out/$name.log" >&2; return 1; }
    printf '%s\t%s\t%s\n' "$name" "$start" "$(date +%s)" >>"$out/progress.tsv"
    tail -n 1 "$out/$name.log" | cut -c1-240
}
python3 arm64-linux/make.py
run_check build ninja -f build/build.ninja -j"${NEO98_NATIVE_JOBS:-10}"
run_check cpu bash arm64-linux/verify.sh
run_check storage bash arm64-linux/verify-storage.sh
run_check chinese bash arm64-linux/verify-chinese.sh "$root"
run_check fonts bash arm64-linux/test-driver.sh "$root"
run_check vulkan bash arm64-linux/verify-vulkan.sh --offscreen
if [[ -n "$iso" ]]; then run_check staging python3 arm64-linux/verify-staging.py "$iso"; fi
run_check files python3 arm64-linux/verify-guest.py "$root" --loops 5
run_check system python3 arm64-linux/verify-system.py "$root"
run_check programs python3 arm64-linux/verify-launch.py "$root"
run_check handlers python3 arm64-linux/verify-handlers.py "$root"
run_check windows python3 arm64-linux/verify-windows.py "$root"
run_check pinyin python3 arm64-linux/verify-windows.py "$root" --pinyin
run_check wordpad python3 arm64-linux/verify-windows.py "$root" --pinyin --wordpad --output build/check/wordpad
run_check documents python3 arm64-linux/verify-documents.py "$root" --cpu fex unicorn
run_check dos python3 arm64-linux/verify-dos.py "$root"
run_check av python3 arm64-linux/verify-av.py "$root"
if command -v pipewire >/dev/null && command -v wireplumber >/dev/null &&
   command -v pipewire-pulse >/dev/null && command -v pactl >/dev/null && command -v parec >/dev/null; then
    run_check pipewire bash arm64-linux/verify-pipewire.sh "$root" --only SOUND3D SOUND STREAM
fi
run_check desktop python3 arm64-linux/verify-desktop.py "$root" --demos
run_check classic python3 arm64-linux/verify-classic.py "$root"
run_check dxdiag python3 arm64-linux/verify-dxdiag.py "$root"
run_check rendering python3 arm64-linux/verify-rendering.py "$root"
run_check sdl python3 arm64-linux/verify-sdl.py "$root"
if [[ -n "$iso" ]]; then
    run_check installed python3 arm64-linux/verify-installed.py "$root" --iso "$iso"
else
    run_check installed python3 arm64-linux/verify-installed.py "$root"
fi
run_check states python3 arm64-linux/verify-state.py "$root"
run_check startup python3 arm64-linux/verify-startup.py "$root"
run_check reuse python3 arm64-linux/verify-actions.py "$root" --rounds 2 --sessions 1 --check-reuse --only $(seq 1 32) --output build/check/reuse
run_check actions python3 arm64-linux/verify-actions.py "$root" --compare --visibility --only $(seq 1 48)
run_check scenes python3 arm64-linux/verify-scenes.py "$root"
run_check graphics python3 arm64-linux/verify-graphics.py "$root" --seconds 16 --min-fps 58 --output build/check/graphics-release
run_check soak python3 arm64-linux/verify-soak.py "$root" --seconds "${NEO98_SOAK_SECONDS:-600}"
sha256sum -c "$out/host.sha256"
mv "$out/progress.tsv" "$out/passed.tsv"
python3 arm64-linux/report.py
echo "All checks passed."
