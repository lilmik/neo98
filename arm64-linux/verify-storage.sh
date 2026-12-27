#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
ulimit -c 0
mkdir -p build/check
for test in host_volume host_volume_names host_volume_outside registry; do
    clang++ -O2 -std=c++17 -DNEO98_RUNTIME_CONTENT -DNEO98_NO_REGISTRY_IMAGE "tools/test_$test.cpp" \
        build/obj/src/{files,registry,volume,system_tree,registry_persist,config_manager}.cpp.o -o "build/check/test_$test"
done
clang++ -std=c++17 -O2 tools/test_text_edit.cpp src/text_edit.cpp -o build/check/test_text_edit
python3 - <<'PY'
import subprocess, tempfile
from pathlib import Path
for test in ("host_volume", "host_volume_names", "host_volume_outside", "registry", "text_edit"):
    with tempfile.TemporaryDirectory() as d:
        (Path(d)/"cdrom").mkdir()
        subprocess.run(["build/check/test_"+test] + ([d] if test.startswith("host_") else []), check=True)
PY
