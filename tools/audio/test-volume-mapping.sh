#!/usr/bin/env bash
# Host-only sandbox test for the elish piecewise volume mapping plugins.
#
# It starts isolated PipeWire/WirePlumber/PipeWire-Pulse instances in a private
# XDG_RUNTIME_DIR (never touching the live desktop audio session), loads a null
# sink, and checks that pactl (libpulse preload), wpctl (WirePlumber mixer
# module), and the PipeWire node channelVolumes all agree on the expected
# piecewise linear amplitude.
#
# Required environment:
#   PW_MODDIR  directory with patched libpipewire-module-protocol-pulse.so and
#              libpipewire-module-pulse-tunnel.so
#   WP_MODDIR  directory with patched libwireplumber-module-mixer-api.so
#
# The libpulse preload shim is compiled from this repository automatically.
set -euo pipefail
cd "$(dirname "$0")/../.."

: "${PW_MODDIR:?set PW_MODDIR to the built patched PipeWire module directory}"
: "${WP_MODDIR:?set WP_MODDIR to the built patched WirePlumber module directory}"

for bin in pipewire wireplumber pipewire-pulse pactl wpctl pw-dump gcc python3; do
    command -v "$bin" >/dev/null 2>&1 || { echo "missing host tool: $bin" >&2; exit 1; }
done

tmp="$(mktemp -d "${TMPDIR:-/tmp}/elish-volume-test.XXXXXX")"
run="$tmp/run"
mkdir -m 700 "$run"
pids=()
cleanup() {
    for pid in "${pids[@]:-}"; do kill "$pid" 2>/dev/null || true; done
    for pid in "${pids[@]:-}"; do wait "$pid" 2>/dev/null || true; done
    rm -rf "$tmp"
}
trap cleanup EXIT

gcc -shared -fPIC -O2 -o "$tmp/shim.so" \
    pkgbuilds/main/libpulse-elish-preload/libpulse-elish-preload.c \
    -lm \
    -Wl,--version-script=pkgbuilds/main/libpulse-elish-preload/libpulse-elish-preload.map

export XDG_RUNTIME_DIR="$run" PIPEWIRE_RUNTIME_DIR="$run"
export PIPEWIRE_MODULE_DIR="$PW_MODDIR:/usr/lib/pipewire-0.3"
export WIREPLUMBER_MODULE_DIR="$WP_MODDIR:/usr/lib/wireplumber-0.5"

/usr/bin/pipewire >"$tmp/pipewire.log" 2>&1 &
pids+=("$!")
for _ in $(seq 1 50); do [ -S "$run/pipewire-0" ] && break; sleep 0.1; done
[ -S "$run/pipewire-0" ] || { cat "$tmp/pipewire.log" >&2; exit 1; }

/usr/bin/wireplumber >"$tmp/wireplumber.log" 2>&1 &
pids+=("$!")
/usr/bin/pipewire-pulse >"$tmp/pipewire-pulse.log" 2>&1 &
pids+=("$!")
for _ in $(seq 1 50); do [ -S "$run/pulse/native" ] && break; sleep 0.1; done
[ -S "$run/pulse/native" ] || { cat "$tmp/pipewire-pulse.log" >&2; exit 1; }
sleep 1

export PULSE_SERVER="unix:$run/pulse/native"
pactl load-module module-null-sink sink_name=test >/dev/null
sleep 1

id="$(pw-dump 2>/dev/null | python3 -c 'import json,sys; d=json.load(sys.stdin); print(next((o["id"] for o in d if o.get("type")=="PipeWire:Interface:Node" and o.get("info",{}).get("props",{}).get("node.name")=="test"),""))')"
[ -n "$id" ] || { echo "test null sink not found in pw-dump" >&2; exit 1; }

node_volumes() {
    pw-dump 2>/dev/null | python3 -c '
import json, sys
d = json.load(sys.stdin)
for o in d:
    if o.get("type") == "PipeWire:Interface:Node" and o.get("info", {}).get("props", {}).get("node.name") == "test":
        for p in o.get("info", {}).get("params", {}).get("Props", []):
            vols = p.get("channelVolumes")
            if vols:
                print(" ".join(str(v) for v in vols))
                raise SystemExit(0)
raise SystemExit("no channelVolumes")
'
}

check_volume() {
    local label="$1" pct="$2" expected="$3"
    local got
    got="$(node_volumes)"
    python3 - "$label" "$pct" "$expected" "$got" <<'PY'
import sys
label, pct, expected, got = sys.argv[1:]
expected = float(expected)
values = [float(v) for v in got.split()]
if not values or any(abs(v - expected) > 0.002 for v in values):
    raise SystemExit(f"{label} {pct}%: expected ~{expected}, got {values}")
print(f"ok {label} {pct}% -> {values}")
PY
}

for pct in 10 25 50 100; do
    case "$pct" in
        10) expected=0.015811 ;;
        25) expected=0.0625 ;;
        50) expected=0.25 ;;
        100) expected=1.0 ;;
    esac

    LD_PRELOAD="$tmp/shim.so" pactl set-sink-volume test "${pct}%" >/dev/null
    sleep 0.2
    check_volume "pactl-preload" "$pct" "$expected"

    wpctl set-volume "$id" "${pct}%" >/dev/null
    sleep 0.2
    check_volume "wpctl-mixer" "$pct" "$expected"
done

echo "volume mapping sandbox passed"
