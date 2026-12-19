#!/bin/bash
# elish: 安装 0010 PLL 修复后，用定向低电平播放验证 8 颗功放。
# 用法：在桌面登录用户下运行 bash verify-speaker.sh
set -euo pipefail
TARGET=${SPEAKER_TARGET:-alsa_output.platform-sound.HiFi__Speaker__sink}
for command in pw-play python3 i2ctransfer; do
  command -v "$command" >/dev/null || { echo "缺少命令：$command"; exit 1; }
done
sudo -v
uname -a
pacman -Q linux-sm8250
printf 'no_hibernate='
cat /sys/module/snd_soc_cs35l41/parameters/no_hibernate
WAV=$(mktemp /tmp/elish-speaker-XXXXXX.wav)
PID=
cleanup() {
  if [ -n "$PID" ]; then kill "$PID" 2>/dev/null || true; fi
  rm -f "$WAV"
}
trap cleanup EXIT
python3 - "$WAV" <<'PY'
import math, struct, sys, wave
with wave.open(sys.argv[1], 'wb') as w:
    w.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
    w.writeframes(b''.join(struct.pack('<hh', *[int(327 * math.sin(2 * math.pi * 440 * i / 48000))] * 2)
                           for i in range(48000 * 8)))
PY
START=$(cut -d ' ' -f 1 /proc/uptime)
echo "定向播放 8 秒低电平测试音：$TARGET"
pw-play --target "$TARGET" "$WAV" &
PID=$!
sleep 2
kill -0 "$PID" || { echo '播放进程提前退出，不能判定通过'; exit 1; }
FAIL=0
for bus in 1 3; do
  for addr in 40 41 42 43; do
    PLL=$(sudo i2ctransfer -f -y "$bus" w4@0x$addr 0x00 0x00 0x2c 0x04 r4)
    PWR=$(sudo i2ctransfer -f -y "$bus" w4@0x$addr 0x00 0x00 0x20 0x14 r4)
    SLOT=$(sudo i2ctransfer -f -y "$bus" w4@0x$addr 0x00 0x00 0x48 0x20 r4)
    printf '%s-00%s PLL=%s GLOBAL_PWR=%s SP_FRAME_RX_SLOT=%s\n' "$bus" "$addr" "$PLL" "$PWR" "$SLOT"
    if [[ "$PLL" != '0x00 0x00 0x06 0x70' || "$PWR" != '0x00 0x00 0x00 0x01' ]]; then FAIL=1; fi
  done
done
wait "$PID"
PID=
LOG=$(sudo dmesg --color=never | awk -v start="$START" '
  /^\[/ { line=$0; sub(/^\[ */, "", line); split(line, fields, "]"); if (fields[1]+0 >= start) print }
')
if printf '%s\n' "$LOG" | grep -E 'PUP timed out|Wake failed|Main AMP event failed'; then FAIL=1; fi
if [ "$FAIL" -ne 0 ]; then
  echo '失败：功放未保持预期配置，或本次播放有启动错误。'
  exit 1
fi
echo '8 颗功放的 PLL 配置和 GLOBAL_EN 正常，本次播放无启动超时。实际出声和各扬声器/左右声道仍需听音确认。'
