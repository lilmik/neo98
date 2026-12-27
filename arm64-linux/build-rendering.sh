#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Selected upstream Win32 regression guests built with the local clang and lld.
source "$(dirname "$0")/guest-tools.sh" rendering
build_guest TEXMAT tools/d3d_texture_matrix_fixture.c
build_guest NOTEX tools/d3d_no_texture_fixture.c
build_guest ALPHA tools/d3d_alpha_boundary_fixture.c
build_guest PALS tools/d3d_palette_capacity_fixture.c
build_guest BIND tools/d3d_stage_binding_fixture.c
build_guest EXECST tools/d3d_execute_state_fixture.c
build_guest PALETTE tools/ddraw_partial_palette_fixture.c
build_guest MODE tools/ddraw_640400_fixture.c
build_guest REOPEN tools/ddraw_reopen_fixture.c
build_guest VIDEO tools/ddraw_video_memory_fixture.c
build_guest POINTER tools/ddraw_pointer_fixture.c
build_guest GLSWAP tools/gl_swap_copy_fixture.c
build_guest GUTIL tools/glide_utilities_fixture.c
