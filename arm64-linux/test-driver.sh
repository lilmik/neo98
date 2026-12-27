#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
ulimit -c 0
mkdir -p build/check
root=${1:-"$HOME/.local/share/neo98/Machines/Windows98-CN"}
libs=$(python3 -c 'import build_fex_host as f;print(*(f.BUILD/p for p in f.LIBRARIES))')
clang++ -O2 -std=c++17 -fuse-ld=lld tools/truetype_machine_probe.cpp \
    build/obj/src/{truetype_machine,x86_cpu,x86_cpu_unicorn,x86_cpu_dual,x86_address_space}.cpp.o \
    build/fex-adapter.o -Wl,--start-group $libs -Wl,--end-group build/unicorn-host/lib/libunicorn.so.2 \
    -pthread -ldl -Wl,-rpath,'$ORIGIN/../unicorn-host/lib' -o build/check/ttprobe
for which in fex unicorn; do
    for name in SIMSUN MARLETT; do
        base=0
        if [[ $name = MARLETT ]]; then base=f000; fi
        NEO98_TRACE_CPU=1 NEO98_CPU=$which timeout 35 build/check/ttprobe "C:\\WINDOWS\\FONTS\\$name.TTF" 13 'Ww' "$root" "$base" >"build/check/$which-$name.log"
        grep -E 'start |open |indices |glyph ' "build/check/$which-$name.log"
    done
    # 4E00h + ASCII '-' = U+4E2D.
    NEO98_CPU=$which timeout 35 build/check/ttprobe 'C:\WINDOWS\FONTS\SIMSUN.TTF' 16 '-' "$root" 4e00 >"build/check/$which-CJK.log"
    grep -E '^glyph - index=[1-9][0-9]* bytes=[1-9][0-9]* .*ok=1$' "build/check/$which-CJK.log"
done
for name in SIMSUN MARLETT CJK; do
    cmp "build/check/fex-$name.log" "build/check/unicorn-$name.log"
done
echo 'CHS GDI32 TrueType x86 glyph parity PASS'
