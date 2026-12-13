#!/bin/sh
# ParkGate RT - real-time measurement run.
#
# Run on the QNX target (or copy it there) after starting nothing else:
#     /data/measure.sh
#
# It produces a markdown table you can paste into RESULTS.md. The two runs
# differ only in the control thread's priority: with --rt=on the control thread
# runs at priority 62 and the competing load at 55; with --rt=off it runs at
# priority 1 and the same load wins. Everything else is identical.
#
# SPDX-License-Identifier: Apache-2.0
set -eu
BIN=${BIN:-/data}
SOCK=${PARKGATE_SOCKET:-/tmp/parkgate.sock}
CYCLES=${CYCLES:-6}
export PARKGATE_SOCKET=$SOCK

echo "## Target"
uname -a
echo
echo "- binary: $BIN/parklock"
ls -l "$BIN/parklock" "$BIN/parkctl" 2>/dev/null || true
echo "- resource manager:"
ls -l /dev/parkctl 2>/dev/null || echo "  (start parklock first if empty)"
echo

run_case() {
    rt=$1
    stress=$2
    log=/tmp/parkgate-$rt-$stress.log
    rm -f "$SOCK"
    "$BIN/parklock" --duration=60 --rt="$rt" --stress="$stress" --quiet \
        --open-ms=150 --close-ms=150 --dwell-ms=200 > "$log" 2>&1 &
    pid=$!
    sleep 1
    "$BIN/parkctl" bench --cycles="$CYCLES" >/dev/null 2>&1 || true
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    printf '| %s | %s | ' "$rt" "$stress"
    awk -F': *' '/reaction latency/ {gsub(/^ +/,"",$2); printf "%s | ", $2}' "$log" | tr -d '\n'
    awk -F': *' '/deadline misses/ {gsub(/^ +/,"",$2); printf "%s | ", $2}' "$log" | tr -d '\n'
    awk -F': *' '/cycle jitter max/ {gsub(/^ +/,"",$2); printf "%s |", $2}' "$log"
    echo
}

echo "## Measurement"
echo
echo "| control priority | stress threads | reaction p50/p99/max | deadline misses | cycle jitter max |"
echo "|---|---|---|---|---|"
run_case on 0
run_case on 2
run_case off 2
echo
echo "Full runs are in /tmp/parkgate-*.log. Paste a run's summary into RESULTS.md."
