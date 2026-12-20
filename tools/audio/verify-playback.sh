#!/usr/bin/env bash
# Run as the logged-in desktop user after installation; the PCM contains silence.
set -euo pipefail
[[ $EUID != 0 ]] || { echo 'Run as the desktop user, not root.' >&2; exit 1; }
target=${SPEAKER_TARGET:-alsa_output.platform-sound.HiFi__Speaker__sink}
wav=$(mktemp /tmp/elish-speaker-silence-XXXXXX.wav)
pid=
cleanup() {
    if [[ -n $pid ]]; then kill "$pid" 2>/dev/null || true; fi
    rm -f -- "$wav"
}
trap cleanup EXIT
python3 - "$wav" <<'PY'
import sys, wave
with wave.open(sys.argv[1], 'wb') as output:
    output.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
    output.writeframes(b'\0' * 48000 * 4 * 12)
PY
wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.20
pw-play --target "$target" "$wav" &
pid=$!
ready=0
for ((attempt=0; attempt<80; attempt++)); do
    kill -0 "$pid"
    status=$(/usr/lib/elish-speaker status)
    if python3 -c 'import json,sys; sys.exit(not json.load(sys.stdin)["ready"])' <<<"$status"; then
        ready=1
        printf '%s\n' "$status"
        break
    fi
    sleep 0.1
done
[[ $ready == 1 ]] || { echo 'Factory calibration was not confirmed while PCM was running.' >&2; exit 1; }
for amp in TRH TLH TRL TLL BRH BLH BLL BRL; do
    for field in R_SELECTED SET_STATUS; do
        amixer -c0 cget "name='$amp DSP1 Protection cd CAL_$field'"
    done
done
python3 - "$status" <<'PY'
import json,re,subprocess,sys
expected=json.loads(sys.argv[1])['resistances']
for amp,value in expected.items():
    text=subprocess.check_output(['amixer','-c0','cget',f"name='{amp} DSP1 Protection cd CAL_R_SELECTED'"],text=True)
    raw=re.search(r': values=(.*)',text)[1]
    selected=int.from_bytes(bytes(int(v,0) for v in raw.split(',')),'big')
    if selected!=value:
        raise SystemExit(f'{amp}: expected {value}, selected {selected}')
print('8/8 selected resistances match this device factory calibration')
PY
wait "$pid"
pid=
echo 'Silent PCM verification passed. Listening comparison is still required.'
