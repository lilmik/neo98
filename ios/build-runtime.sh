#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
cd "$PROJECT_DIR/.."
exec python3 ios/build_core.py "$PLATFORM_NAME"
