#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
ulimit -c 0
# test_cpu_switch explicitly requests the Linux x86-64 native backend.
# test_cpu_image_data is for 16 KiB host pages.
printf '%s\n' tools/test_cpu_{bound,code_flush,code_release,dual_unmap,mixed_page,nested_run,page_rights,reserved_opcodes,ring_alias,segment_load,self_patch}.cpp tools/test_fex_{branch_cache,code_placement,data_placement}.cpp | xargs -n1 -P4 bash arm64-linux/test-link.sh
python3 arm64-linux/check.py | tee build/check.log
clang++ -std=c++17 -O2 -Ithird_party/unicorn/include arm64-linux/test-mirror.cpp \
    build/unicorn-host/lib/libunicorn.so.2 -Wl,-rpath,'$ORIGIN/../unicorn-host/lib' -ldl -o build/check/test-mirror
timeout 40 build/check/test-mirror
# Keep the GUI and its global constructors, but use the benchmark entry point.
llvm-objcopy --redefine-sym main=neo98_gui_main build/obj/tools/neo98_linux.cpp.o build/check/gui.o
clang++ -O2 -std=c++17 -c arm64-linux/bench.cpp -o build/check/bench.o
python3 - <<'PY'
import subprocess,shlex
cmd=shlex.split(subprocess.check_output(['ninja','-f','build/build.ninja','-t','commands','build/neo98-fast'],text=True).splitlines()[-1])
assert cmd[-1]=='build/neo98-fast'
cmd[-1]='build/bench-host'
i=cmd.index('build/obj/tools/neo98_linux.cpp.o')
cmd[i:i+1]=['build/check/gui.o','build/check/bench.o']
subprocess.run(cmd,check=True)
PY
for engine in fex unicorn; do
  NEO98_TRACE_CPU=1 NEO98_CPU=$engine timeout 30 build/bench-host
done | tee build/bench-host.log
bash arm64-linux/test-link.sh arm64-linux/bench-workloads.cpp arm64-linux/test-cpuid.cpp arm64-linux/test-session.cpp
python3 arm64-linux/verify-reuse.py
NEO98_CPU=fex timeout 30 build/check/test-cpuid
for engine in fex unicorn; do
    NEO98_CPU=$engine timeout 35 build/check/bench-workloads | tee "build/check/$engine-workloads.log"
done
