#!/bin/bash
set -eu
date -s "@${1:?Pass host epoch seconds}"
echo 0 > /sys/module/qcom_scm/parameters/qseecom_listener_whitelist
systemctl stop qsee-app-loader@gfenu qsee-supplicant
install -m755 /home/user/qsee-supplicant-debug /run/qsee-supplicant-debug
mkdir -p /run/systemd/system/qsee-supplicant.service.d
cat > /run/systemd/system/qsee-supplicant.service.d/fp-debug.conf <<'UNIT'
[Service]
ExecStart=
ExecStart=/run/qsee-supplicant-debug --state-dir /var/lib/qsee-supplicant
UNIT
systemctl daemon-reload
systemctl start qsee-supplicant qsee-app-loader@gfenu
echo 'file qcom_scm.c +p' > /sys/kernel/debug/dynamic_debug/control
gfharness --power 3 > /home/user/fp-power-debug.log 2>&1 &
power_pid=$!
sleep 1
grep -E 'gpio125 |gpio23 ' /sys/kernel/debug/gpio
grep -E 'vreg_l10a' /sys/kernel/debug/regulator/regulator_summary || true
wait "$power_pid"
# Offset verified against the installed 0013 kernel vmlinux disassembly:
# __scm_smc_call+0xf0 has the original SMC a0 in x0, before errno remapping.
trace=/sys/kernel/tracing
if echo 'p:fp_smc_raw __scm_smc_call+0xf0 raw=%x0:s64 fn=+40($stack):x64 a1=+16($stack):s64 a2=+24($stack):s64 a3=+32($stack):s64' >> "$trace/kprobe_events"; then
    echo 'raw < 0' > "$trace/events/kprobes/fp_smc_raw/filter"
    echo 1 > "$trace/events/kprobes/fp_smc_raw/enable"
fi
timeout 25s gfharness --enumerate > /home/user/fp-enumerate-debug.log 2>&1 || true
grep -E '^---|status=|INVOKE' /home/user/fp-enumerate-debug.log
journalctl -u qsee-supplicant -b --no-pager | tail -90
dmesg | grep -E 'qseecom|goodix|gfenu' | tail -65

if [ -d "$trace/events/kprobes/fp_smc_raw" ]; then
    cat "$trace/trace" > /home/user/fp-smc-raw.log
    tail -25 /home/user/fp-smc-raw.log
    echo 0 > "$trace/events/kprobes/fp_smc_raw/enable"
    echo '-:fp_smc_raw' >> "$trace/kprobe_events"
fi
