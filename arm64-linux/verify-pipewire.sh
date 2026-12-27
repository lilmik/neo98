#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A private PipeWire instance with no hardware or microphone nodes. Run only
# session policy (never the hardware discovery profiles) on its private bus.
set -eo pipefail
cd "$(dirname "$0")/.."
source arm64-linux/env
umask 077
root=$(realpath "$1")
shift
lab=$(mktemp -d /tmp/neo98-audio.XXXXXXXX)
pids=()
stop_audio_lab() {
    if [[ -n "${pids[*]}" ]]; then
        kill "${pids[@]}" >/dev/null 2>&1 || true
        wait || true
    fi
    rm -rf -- "$lab"
}
trap stop_audio_lab EXIT
export HOME="$lab" XDG_RUNTIME_DIR="$lab/run" XDG_CONFIG_HOME="$lab/config" XDG_CACHE_HOME="$lab/cache"
export XDG_DATA_HOME="$lab/data" XDG_STATE_HOME="$lab/state" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$lab/no-system"
export GIO_USE_VFS=local PIPEWIRE_RUNTIME_DIR="$lab/run" PIPEWIRE_REMOTE=pipewire-0
export PULSE_SERVER="unix:$lab/run/pulse/native" PULSE_SINK=neo98-silent PULSE_SOURCE=neo98-silent.monitor
unset PIPEWIRE_CONFIG_DIR PIPEWIRE_CONFIG_NAME PIPEWIRE_CONFIG_PREFIX WIREPLUMBER_CONFIG_DIR PULSE_CLIENTCONFIG
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/pipewire/pipewire.conf.d"
# Do not auto-activate desktop services such as the document portal.
export DBUS_SESSION_BUS_ADDRESS="unix:path=$lab/run/bus" NEO98_PRIVATE_AUDIO_BUS=1
cat >"$lab/dbus.conf" <<CONF
<busconfig>
  <type>session</type><listen>$DBUS_SESSION_BUS_ADDRESS</listen><auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/>
  </policy>
</busconfig>
CONF
dbus-daemon --nofork --config-file="$lab/dbus.conf" >"$lab/bus.log" 2>&1 & pids+=($!)
for t in {1..100}; do [[ -S "$lab/run/bus" ]] && break; sleep .02; done
test -S "$lab/run/bus"
cat >"$XDG_CONFIG_HOME/pipewire/pipewire.conf.d/90-test.conf" <<'CONF'
context.properties = { default.clock.rate = 48000 }
context.objects = [
  { factory = adapter args = {
    factory.name = support.null-audio-sink
    node.name = neo98-silent
    node.description = Neo98Test
    media.class = Audio/Sink
    audio.position = [ FL FR ]
    audio.channels = 2
  }}
]
CONF
pipewire >"$lab/server.log" 2>&1 & pids+=($!)
for t in {1..100}; do [[ -S "$lab/run/pipewire-0" ]] && break; sleep .02; done
test -S "$lab/run/pipewire-0"
wireplumber -p policy >"$lab/policy.log" 2>&1 & pids+=($!)
pipewire-pulse >"$lab/pulse.log" 2>&1 & pids+=($!)
for t in {1..100}; do [[ -S "$lab/run/pulse/native" ]] && break; sleep .02; done
test -S "$lab/run/pulse/native"
for t in {1..50}; do
    if [[ "$(pactl list short sinks | cut -f2)" == "$PULSE_SINK" ]]; then break; fi
    sleep .04
done
[[ "$(pactl list short sinks | cut -f2)" == "$PULSE_SINK" ]]
[[ "$(pactl list short sources | cut -f2)" == "$PULSE_SOURCE" ]]
pactl list short sinks
python3 arm64-linux/verify-av.py "$root" --private-monitor "$@"
