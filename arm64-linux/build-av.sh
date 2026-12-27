#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
source "$(dirname "$0")/guest-tools.sh" av
build_guest MOUSE tools/dinput_vxd_fixture.c
build_guest KEYBD tools/dinput_keyboard_fixture.c
build_guest SOUND tools/dsound_fixture.c
build_guest SOUND3D tools/dsound_3d_fixture.c
build_guest STREAM tools/dsound_stream_fixture.c
build_guest NOTIFY tools/dsound_notify_fixture.c
build_guest VOICES tools/dsound_voice_capacity_fixture.c
echo "DirectInput and DirectSound fixtures built in $dest"
