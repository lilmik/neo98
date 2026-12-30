#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Use the SDK selected by FLUTTER_ROOT or the developer's PATH.
set -eu
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
if [ -z "${FLUTTER_ROOT:-}" ]; then
    binary=$(command -v flutter || true)
    if [ -z "$binary" ]; then
        echo "error: Set FLUTTER_ROOT to a Flutter SDK with iOS engine artifacts." >&2
        exit 1
    fi
    FLUTTER_ROOT=$(python3 -c 'from pathlib import Path;import sys;print(Path(sys.argv[1]).resolve().parents[1])' "$binary")
fi
export FLUTTER_ROOT
export FLUTTER_APPLICATION_PATH="$PROJECT_DIR/../mobile"
export FLUTTER_BUILD_DIR=build
export FLUTTER_TARGET=lib/main.dart
export FLUTTER_SUPPRESS_ANALYTICS=true
export TREE_SHAKE_ICONS=false
cd "$FLUTTER_APPLICATION_PATH"
if [ "$1" = build ] && { [ ! -e .dart_tool/package_config.json ] ||
       [ pubspec.yaml -nt .dart_tool/package_config.json ] || [ pubspec.lock -nt .dart_tool/package_config.json ]; }; then
    "$FLUTTER_ROOT/bin/flutter" --no-version-check pub get --offline
fi
"$FLUTTER_ROOT/packages/flutter_tools/bin/xcode_backend.sh" "$1"
if [ "$1" = embed_and_thin ]; then
    root="$PROJECT_DIR/.."
    target="$TARGET_BUILD_DIR/$UNLOCALIZED_RESOURCES_FOLDER_PATH/Acknowledgements"
    deps="$root/build/ios/${NEO98_CORE_DIR:-$PLATFORM_NAME}"
    mkdir -p "$target"
    cp "$root/COPYING" "$root/mobile/THIRD_PARTY.md" "$root"/LICENSES/DOSBox-Pure-*.txt \
       "$root"/LICENSES/Unicorn-*.txt "$root/LICENSES/stb-LICENSE.txt" "$target/"
    cp "$FLUTTER_ROOT/LICENSE" "$target/Flutter.txt"
    cp "$deps/freetype-VER-2-14-1/docs/FTL.TXT" "$target/FreeType.txt"
    tar -xOf "$root/build/ios/downloads/zlib-1.3.1.tar.gz" zlib-1.3.1/LICENSE > "$target/zlib.txt"
    sed -n '1,/^\*\//p' "$deps/zlib-1.3.1/contrib/minizip/unzip.h" > "$target/Minizip.txt"
fi
