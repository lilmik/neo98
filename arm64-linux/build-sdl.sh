#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build the public-domain tests from SDL's own Win32 SDK. Its original
# SDL.dll stays in the test directory, separate from the desktop runtime.
source "$(dirname "$0")/guest-tools.sh" sdl-guest
sdk=SDL-devel-1.2.15-mingw32.tar.gz
sha=d51eedfe7e07893d6c93a2d761c6ccc91d04b5f68a2ecabdbef83b7a1fef9cde
mkdir -p build/external
file=$PWD/build/external/$sdk
if [[ ! -f "$file" ]]; then
    temp=$(mktemp "$file.XXXXXX")
    trap 'rm -f "$temp"' EXIT
    curl --fail --silent --show-error --location --proto '=https' --max-time 120 --retry 2 \
         "https://www.libsdl.org/release/$sdk" -o "$temp"
    printf '%s  %s\n' "$sha" "$temp" | sha256sum -c -
    mv "$temp" "$file"
else
    printf '%s  %s\n' "$sha" "$file" | sha256sum -c -
fi
tar -xzf "$file" --no-same-owner --no-same-permissions --exclude='*/._*' --strip-components=1 -C "$dest" \
    SDL-1.2.15/{include/SDL,bin/SDL.dll,lib/libSDL.dll.a,COPYING,test/{COPYING,testsprite.c,testalpha.c,testgl.c,testpalette.c,testvidinfo.c,icon.bmp,sail.bmp}}
cp "$dest"/test/{icon,sail}.bmp "$dest/bin/"
flags=(--target=i686-w64-windows-gnu --sysroot="$mingw" -I"$dest/include/SDL" -D__USE_MINGW_ANSI_STDIO=0
       -DHAVE_OPENGL=1 -std=gnu11 -O2 -ffreestanding -fno-builtin -fno-ident -fno-stack-protector)
clang "${flags[@]}" -c arm64-linux/sdl-main.c -o "$dest/entry.obj"
for name in sprite alpha gl palette vidinfo; do
    exe=${name^^}
    clang "${flags[@]}" -c "$dest/test/test$name.c" -o "$dest/$exe.obj"
    lld-link /safeseh:no /entry:mainCRTStartup /out:"$dest/bin/$exe.EXE" /subsystem:windows,4.0 \
        /timestamp:0 /nodefaultlib /machine:x86 "$dest/entry.obj" "$dest/$exe.obj" "$dest/lib/libSDL.dll.a" \
        "$mingw"/lib/lib{opengl32,glu32,gdi32,user32,winmm,kernel32,msvcrt,mingwex,moldname,mingw32}.a
done
echo "Built SDL 1.2.15 guest tests in $dest/bin"
