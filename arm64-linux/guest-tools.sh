#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build x86 guests against the MinGW import libraries, without a host CRT.
set -euo pipefail
cd "$(dirname "$0")/.."
(
    cd build/local
    for pkg in mingw-w64-common mingw-w64-i686-dev; do
        if ! compgen -G "$pkg"'_*.deb' >/dev/null; then apt-get download "$pkg"; fi
        dpkg-deb -x "$pkg"_*.deb .
    done
)
source arm64-linux/env
unset CPATH
dest="$PWD/build/check/$1"
mingw="$U/i686-w64-mingw32"
mkdir -p "$dest"
build_guest() {
    local name=$1 src=$2
    shift 2
    clang --target=i686-w64-windows-gnu --sysroot="$mingw" -O2 -ffreestanding \
        -fno-stack-protector -fno-builtin -fno-ident -c "$src" "$@" -o "$dest/$name.obj"
    lld-link /safeseh:no /entry:mainCRTStartup /out:"$dest/$name.EXE" /subsystem:"${subsystem:-windows}" \
        /timestamp:0 /nodefaultlib /machine:x86 "$dest/$name.obj" \
        "$mingw"/lib/lib{opengl32,gdi32,user32,winmm,ddraw,dxguid,dinput,dsound,kernel32,msvcrt,ole32,advapi32,shell32}.a
}
