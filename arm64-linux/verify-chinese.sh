#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
mkdir -p build/check
root=${1:-"$HOME/.local/share/neo98/Machines/Windows98-CN"}
clang++ -std=c++17 -O2 -DNEO98_RUNTIME_CONTENT arm64-linux/test-chinese.cpp src/win98_nls.cpp src/dialog_template.cpp -ffunction-sections -fdata-sections src/gdi_font_catalog.cpp src/dib_text.cpp src/dibeng.cpp src/win98_rect.cpp -Wl,--gc-sections -l:libfreetype.so.6 -o build/check/test-chinese
build/check/test-chinese "$root"
clang++ -std=c++17 -O2 -DNEO98_RUNTIME_CONTENT tools/test_code_page_import.cpp -o build/check/test-code-page-import
build/check/test-code-page-import
clang++ -std=c++17 -O2 -DNEO98_RUNTIME_CONTENT -DNEO98_NO_REGISTRY_IMAGE \
    arm64-linux/test-chinese-paths.cpp build/obj/src/{files,registry,volume,system_tree,registry_persist,config_manager,text_edit}.cpp.o -o build/check/test-chinese-paths
python3 - "$root" <<'PY'
import sys, tempfile, subprocess
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['build/check/test-chinese-paths', sys.argv[1], d],check=True)
PY
