#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
source "$(dirname "$0")/guest-tools.sh" graphics
python3 tools/d3d_demo.py --build
cp build/direct3d/DEMO3D.EXE "$dest/"
for depth in 8 16 32; do
    build_guest "STAR$depth" arm64-linux/ddraw-scroll.c "-DDEPTH=$depth"
    build_guest "SCALE$depth" arm64-linux/ddraw-scroll.c "-DDEPTH=$depth" -DSCALE_TO_DESKTOP
done
build_guest FLIP tools/ddraw_flip_pace_fixture.c
build_guest EXECUTE tools/d3d_execute_texture_fixture.c
build_guest LEGACY tools/d3d_legacy_texture_fixture.c
build_guest GLPYR tools/gl_pyramid_fixture.c -DINTERACTIVE
build_guest GLTEXT tools/gl_pyramid_fixture.c -DINTERACTIVE -DTEXTURED
build_guest GLFULL tools/gl_pyramid_fixture.c -DINTERACTIVE -DARRAYS -DGL_DESKTOP
build_guest GLMULTI tools/gl_pyramid_fixture.c -DINTERACTIVE -DTEXTURED -DGL_DESKTOP -DMULTITEXTURE
build_guest GLIDE tools/glide_fixture.c -DINTERACTIVE -DMOVING
build_guest GLIDET tools/glide_fixture.c
build_guest D3D7 tools/d3d_pyramid_fixture.c -DINTERACTIVE -DTNL
build_guest D3D8 tools/d3d89_pyramid_fixture.c -DPYRAMID_FRAMES=1200 -DTNL -DTEXTURED -DBUFFERS
build_guest D3D9 tools/d3d89_pyramid_fixture.c -DPYRAMID_FRAMES=1200 -DDX9 -DTNL -DTEXTURED -DBUFFERS
build_guest PANEL8 tools/d3d89_pyramid_fixture.c -DINTERACTIVE -DTNL -DTEXTURED -DBUFFERS -DPYRAMID_DESKTOP
build_guest D9FULL tools/d3d89_pyramid_fixture.c -DINTERACTIVE -DDX9 -DTNL -DTEXTURED -DBUFFERS -DPYRAMID_DESKTOP
build_guest SHADER9 tools/d3d89_pyramid_fixture.c -DPYRAMID_FRAMES=1200 -DDX9 -DTNL \
    -DTEXTURED -DDECL -DVSHADER=20 -DSHADER=14 -DBLIT -DQUERY
build_guest DEMO9 tools/d3d89_pyramid_fixture.c -DINTERACTIVE -DDX9 -DTNL \
    -DTEXTURED -DDECL -DVSHADER=20 -DSHADER=14 -DBLIT -DQUERY
build_guest PANEL9 tools/d3d89_pyramid_fixture.c -DINTERACTIVE -DDX9 -DTNL \
    -DTEXTURED -DDECL -DVSHADER=20 -DSHADER=14 -DBLIT -DQUERY -DPYRAMID_DESKTOP -DBLIT_PATTERN
echo "Win32 graphics fixtures built in $dest"
