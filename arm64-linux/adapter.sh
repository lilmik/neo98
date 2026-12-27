#!/bin/bash
set -e
source arm64-linux/env
clang++ -std=gnu++20 -DARCHITECTURE_arm64=1 -DFEX_DISABLE_TELEMETRY=1 -O3 -mcpu=native $(python3 -c 'import build_fex_host as b;print(*["-I"+str(i) for i in b.include_directories()])') -c tools/host_fex_cpu.cpp -o build/fex-adapter.o
