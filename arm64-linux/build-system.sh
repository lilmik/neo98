#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
source "$(dirname "$0")/guest-tools.sh" system
build_guest THREAD tools/thread_fixture.c
build_guest CONTROLT tools/thread_control_fixture.c -DTHREAD_CONTROL_STANDALONE
build_guest CAPACITY tools/thread_capacity_fixture.c
build_guest METADATA tools/heap_metadata_fixture.c
build_guest WINEVENT tools/win_event_fixture.c
build_guest CAPTHR tools/capture_thread_fixture.c
build_guest CAPQUEUE tools/capture_queue_fixture.c
build_guest CAPFRONT tools/capture_foreground_fixture.c
printf '#include "heap_fixture.c"\nvoid mainCRTStartup(void) { run_heap_test(); ExitProcess(0); }\n' >"$dest/heap.c"
subsystem=console build_guest ALLOC "$dest/heap.c" -Itools
