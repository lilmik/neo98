#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
cd "$PROJECT_DIR/.."
case "${NEO98_TCI_VARIANT:-REUSE}" in
    DEFAULT) exec python3 ios/build_core.py "$PLATFORM_NAME" ;;
    COMBINED|ASM|REGS|ASM_REGS) exec python3 ios/build_core.py "$PLATFORM_NAME" --tci-arm64 ;;
    REP|INDIRECT|PATHS) exec python3 ios/build_core.py "$PLATFORM_NAME" --tci-paths ;;
    RAM|FUSION|TUNED|COMPACT|REUSE) exec python3 ios/build_core.py "$PLATFORM_NAME" --tci-tuned ;;
    *) echo "error: Unknown NEO98_TCI_VARIANT" >&2; exit 1 ;;
esac
