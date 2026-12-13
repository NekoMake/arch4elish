#!/bin/bash
set -eu
date -s "@${1:?host epoch}"
echo 'file qcom_scm.c +p' > /sys/kernel/debug/dynamic_debug/control
systemctl stop qsee-app-loader@gfenu
/usr/local/bin/gfharness --power 45 > /home/user/fp-power-before-ta.log 2>&1 &
power_pid=$!
trap 'kill "$power_pid" 2>/dev/null || true; wait "$power_pid" 2>/dev/null || true' EXIT
sleep 1
kill -0 "$power_pid"
grep -E 'gpio125 |gpio23 ' /sys/kernel/debug/gpio
grep 'vreg_l10a' /sys/kernel/debug/regulator/regulator_summary
systemctl start qsee-app-loader@gfenu
systemctl show qsee-app-loader@gfenu -p ActiveState -p MainPID
for mode in 4 3 2 1; do
    log=/home/user/fp-power-before-ta-mode${mode}.log
    echo "=== detect mode $mode, power held across TA load ==="
    if ! GF_ALREADY_POWERED=1 GF_DETECT_MODE=$mode timeout 12s /home/user/gfharness-detect-mode --detect > "$log" 2>&1; then
        cat "$log"
        break
    fi
    grep -E 'status=|payload.512|INVOKE|POWER:|RESET:' "$log"
    if grep -q 'cmd 1000: status=0 ' "$log"; then break; fi
done
dmesg | grep -E 'qseecom|gfenu|goodix' | tail -25
