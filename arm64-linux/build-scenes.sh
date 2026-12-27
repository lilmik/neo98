#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
source "$(dirname "$0")/guest-tools.sh" scenes
build_guest COMPAT arm64-linux/d3d-scenes.c -D__USE_MINGW_ANSI_STDIO=0 -DLEGACY_INTERFACES
build_guest D3DHAL arm64-linux/d3d-scenes.c -D__USE_MINGW_ANSI_STDIO=0
