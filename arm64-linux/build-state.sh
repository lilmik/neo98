#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Validate all static field and callback rules before publishing a build.
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
export LC_ALL=C NEO98_LLVM_BIN="$U/lib/llvm-19/bin"
export NEO98_NATIVE_JOBS="${NEO98_NATIVE_JOBS:-8}"
umask 077
ulimit -c 0
if [[ $# -gt 1 || -n $1 && $1 != --install ]]; then
    echo "usage: bash arm64-linux/build-state.sh [--install]" >&2
    exit 2
fi
exec 9>build/.state-build.lock
flock 9
python3 arm64-linux/make.py --state
ninja -f build/state.ninja -j"$NEO98_NATIVE_JOBS"
python3 tools/state_layout.py --binary "$PWD/build/neo98-state" &
layout=$!
python3 tools/state_frames.py --binary "$PWD/build/neo98-state" &
frames=$!
failed=0
wait "$layout" || failed=1
wait "$frames" || failed=1
if ((failed)); then
    echo "State checks failed. The installed build is unchanged." >&2
    exit 1
fi
if [[ $1 == --install ]]; then
    python3 - <<'PY'
import os
from pathlib import Path
import shutil
import tempfile
import state_layout

binary = Path('build/neo98-state')
table = Path(str(binary) + '.layout')
identity = state_layout.build_identity(binary)
with table.open('rb') as stream:
    head = stream.read(48)
if (len(identity) != 16 or identity == bytes(16) or head[:8] != b'A98LAY04'
        or head[28:44] != identity or table.stat().st_size <= 48):
    raise SystemExit('The state layout does not match the executable')
by_id = binary.parent / '.state-layouts' / (identity.hex() + '.layout')
by_id.parent.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=binary.parent) as work:
    def publish(source, target):
        path = Path(work) / target.name
        shutil.copy2(source, path)
        os.replace(path, target)
    # Already running processes continue to look up their original build IDs.
    publish(table, by_id)
    publish(table, binary.with_name('neo98-host.layout'))
    publish(binary, binary.with_name('neo98-host'))
print('Installed build', identity.hex())
PY
fi
