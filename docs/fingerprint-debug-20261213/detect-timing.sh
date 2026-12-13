#!/bin/bash
set -eu
date -s "@${1:?host epoch}"
for delay in 500 2000 5000; do
    echo "=== settle ${delay}ms ==="
    log=/home/user/fp-detect-${delay}.log
    if ! GF_SETTLE_MS=$delay timeout 15s /home/user/gfharness-detect --detect > "$log" 2>&1; then
        cat "$log"
        echo 'Detection ioctl failed; stopping further calls.'
        break
    fi
    grep -E 'status=|sensor powered|INVOKE|RESET:|POWER:' "$log"
done
dmesg | grep -E 'qseecom|goodix|gfenu' | tail -25
