#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
ulimit -c 0
mkdir -p build/check
checks=(vulkan dos_voodoo_vulkan d3d_shader_msl opengl_arrays)
lvp=/usr/share/vulkan/icd.d/lvp_icd.aarch64.json
if [[ $1 != --offscreen || -r "$lvp" ]]; then checks+=(vulkan_present); fi
for test in "${checks[@]}"; do
    extra=()
    run=()
    case "$test" in
        dos_voodoo_vulkan) extra=(-DNEO98_WITH_VULKAN src/dos_voodoo.cpp) ;;
        d3d_shader_msl) extra=(-DNEO98_SHADER_VULKAN) ;;
        opengl_arrays) extra=(build/obj/src/opengl_context.cpp.o) ;;
        vulkan_present)
            # Xvfb lacks DRI3. Use Lavapipe for XGetImage comparisons only.
            # The offscreen tests above and the frame timings use the real GPU.
            if [[ $1 == --offscreen ]]; then
                echo "Checking presentation pixels in a private Xvfb using Lavapipe"
                run=(env VK_ICD_FILENAMES="$lvp" VK_DRIVER_FILES="$lvp"
                     xvfb-run -a -s "-screen 0 800x600x24 -nolisten tcp")
            fi ;;
    esac
    clang++ -DNEO98_RUNTIME_CONTENT -O2 -std=c++17 -o build/check/test_$test tools/test_$test.cpp "${extra[@]}" \
        build/obj/tools/{host_vulkan,vulkan_program}.cpp.o build/obj/src/d3d_shader_msl.cpp.o \
        -l:libvulkan.so.1 -l:libX11.so.6 -ldl -pthread
    NEO98_GPU=vulkan timeout 90 "${run[@]}" build/check/test_$test 2>&1 | tee build/check/$test.log
    if grep -Eq 'SKIP|Validation Error|SYNC-HAZARD|VUID-' build/check/$test.log; then exit 1; fi
done
