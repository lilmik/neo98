#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
env -u CPATH PYTHONPATH="$PWD:$PWD/tools" NEO98_LLVM_BIN="$U/lib/llvm-19/bin" python3 tools/build_host_devices.py
if [[ $1 == --tests ]]; then
    python3 arm64-linux/make.py
    ninja -j8 -f build/build.ninja build/check/test-host-devices
    source arm64-linux/guest-tools.sh devices-bin
    build_guest GUEST tools/host_devices_fixture.c
fi
