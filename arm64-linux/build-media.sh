#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
source "$(dirname "$0")/guest-tools.sh" media-guest
build_guest DSHOW tools/directshow_mpeg_fixture.c -DSTRSAFE_NO_DEPRECATE -DNEO98_MEDIA_TIMES
build_guest QTZVXD tools/quartz_vxd_fixture.c
