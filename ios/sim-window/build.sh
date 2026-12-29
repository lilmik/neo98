#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Build only. This script never starts or stops a simulator.
set -eu
cd "$(dirname "$0")/../.."
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
out="$PWD/build/ios/Neo98Mouse.app"
mkdir -p "$out/Contents/MacOS" "$out/Contents/Resources"
# shellcheck disable=SC2046
xcrun --sdk macosx clang++ -std=c++17 -O2 -fobjc-arc -Wall -Wextra -Wno-missing-field-initializers \
    $(sdl2-config --cflags) ios/sim-window/main.mm $(sdl2-config --libs) -framework AppKit \
    -o "$out/Contents/MacOS/Neo98Mouse"
python3 - "$out/Contents" <<'PY'
import pathlib, plistlib, secrets, sys
app = pathlib.Path(sys.argv[1])
(app/'Info.plist').write_bytes(plistlib.dumps({
    'CFBundleName': 'Neo98Mouse', 'CFBundleDisplayName': 'Neo98Mouse 实体鼠标调试',
    'CFBundleIdentifier': 'org.neo98.SimulatorWindow', 'CFBundlePackageType': 'APPL',
    'CFBundleExecutable': 'Neo98Mouse', 'CFBundleVersion': '1',
    'NSHighResolutionCapable': True, 'NSPrincipalClass': 'NSApplication',
}))
(app/'Resources'/'Session.txt').write_text('/n98-' + secrets.token_hex(12))
PY
codesign --force --sign - "$out"
echo "$out"
