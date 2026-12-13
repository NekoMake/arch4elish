#!/bin/bash
set -eu
date -s "@${1:?host epoch}"
systemctl stop qsee-app-loader@gfenu qsee-supplicant
power_pid=
cleanup() {
    if [ -n "$power_pid" ]; then
        kill "$power_pid" 2>/dev/null || true
        wait "$power_pid" 2>/dev/null || true
    fi
    systemctl start qsee-supplicant qsee-app-loader@gfenu
}
trap cleanup EXIT
if [ ! -d /sys/module/elish_qsee_log ]; then
    insmod /home/user/elish_qsee_log.ko
fi
dmesg | grep elish_qsee_log | tail -5
/usr/local/bin/gfharness --power 40 > /home/user/fp-log-power.log 2>&1 &
power_pid=$!
sleep 1
kill -0 "$power_pid"
systemctl start qsee-supplicant qsee-app-loader@gfenu
GF_ALREADY_POWERED=1 GF_DETECT_MODE=4 GF_LOGDUMP=4 timeout 12s /home/user/gfharness-detect-mode --detect > /home/user/fp-log-detect.log 2>&1
cat /sys/kernel/debug/elish_qsee_log/raw > /home/user/fp-qsee-log.raw
grep -E 'status=|payload.512|INVOKE' /home/user/fp-log-detect.log
