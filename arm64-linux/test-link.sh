#!/bin/bash
set -e
source arm64-linux/env
mkdir -p build/check
libs=$(python3 -c 'import build_fex_host as f;print(*(f.BUILD/p for p in f.LIBRARIES))')
for s in "$@"; do
 name=$(basename "$s" .cpp)
 clang++ -O2 -std=c++17 -fuse-ld=lld "$s" build/obj/src/{x86_cpu,x86_cpu_unicorn,x86_cpu_dual,x86_address_space}.cpp.o build/fex-adapter.o -Wl,--start-group $libs -Wl,--end-group build/unicorn-host/lib/libunicorn.so.2 -pthread -ldl -Wl,-rpath,'$ORIGIN/../unicorn-host/lib' -o build/check/$name
done
