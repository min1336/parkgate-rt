#!/bin/sh
# ParkGate RT - last mile: build for QNX 8.0, boot the QEMU target, collect the
# evidence a judge looks for, and measure.
#
# Run on the Linux host that has QNX SDP 8.0 installed (Ubuntu 22.04/24.04 or
# WSL2 Ubuntu), from anywhere:
#
#     sh scripts/qnx-lastmile.sh              # build + image + evidence + measure
#     sh scripts/qnx-lastmile.sh build        # build only (writes evidence/build-qnx.log)
#     sh scripts/qnx-lastmile.sh evidence     # reuse a running target, collect evidence
#     sh scripts/qnx-lastmile.sh stop         # stop the QEMU target
#
# Environment:
#     QNX_ENV     path to qnxsdp-env.sh (default ~/qnx800/qnxsdp-env.sh)
#     QNX_VARIANT qcc variant (default gcc_ntox86_64)
#     TARGET_IP   skip detection and use this target address
#     SSH_IDENT   public key used when building the image (default ~/.ssh/id_ed25519.pub)
#
# SPDX-License-Identifier: Apache-2.0
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
QNX_ENV=${QNX_ENV:-$HOME/qnx800/qnxsdp-env.sh}
QNX_VARIANT=${QNX_VARIANT:-gcc_ntox86_64}
SSH_IDENT=${SSH_IDENT:-$HOME/.ssh/id_ed25519.pub}
EVID=$ROOT/evidence
TARGET_IP=${TARGET_IP:-}

need() { command -v "$1" >/dev/null 2>&1 || { echo "missing: $1" >&2; exit 1; }; }
say()  { printf '\n== %s\n' "$*"; }

preflight() {
    need make
    if ! command -v qcc >/dev/null 2>&1; then
        [ -f "$QNX_ENV" ] || { echo "qcc not on PATH and $QNX_ENV not found" >&2; exit 1; }
        # shellcheck disable=SC1090
        . "$QNX_ENV"
    fi
    need qcc
    qcc -V | sed -n '1,12p'
    echo "QNX_HOST=$(qcc -V | head -1)"
}

build() {
    mkdir -p "$EVID"
    cd "$ROOT"
    say "building for QNX ($QNX_VARIANT)"
    make clean >/dev/null 2>&1 || true
    {
        echo "## host"; uname -a
        echo "## qcc -V"; qcc -V
        echo "## make"
        make QNX_VARIANT="$QNX_VARIANT" parklock parkctl 2>&1
        echo "## file"
        file parklock parkctl
    } | tee "$EVID/build-qnx.log"

    say "check: the interpreter must be the QNX loader"
    if file parklock | grep -q 'ldqnx-64'; then
        echo "OK   parklock is a QNX binary"
    else
        echo "FAIL parklock is not a QNX binary - check QNX_VARIANT (qcc -V)" >&2
        exit 1
    fi
}

target_ip() {
    if [ -n "$TARGET_IP" ]; then echo "$TARGET_IP"; return; fi
    mkqnximage --type=qemu --getip
}

image() {
    need mkqnximage
    need qemu-system-x86_64
    need ssh
    need scp
    say "building the QEMU image and copying the binaries"
    IMAGE_DIR=${IMAGE_DIR:-$HOME/qnx-images/parkgate} sh "$ROOT/build/qemu.sh" image
    TARGET_IP=$(target_ip)
    echo "target: $TARGET_IP"
}

remote() {
    ip=$(target_ip)
    ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
        -o ConnectTimeout=10 "root@$ip" "$@"
}

evidence() {
    ip=$(target_ip)
    mkdir -p "$EVID"
    say "collecting runtime evidence from $ip"
    {
        echo "## uname";  remote 'uname -a'
        echo; echo "## /dev/parkctl"; remote 'ls -l /dev/parkctl'
        echo; echo "## start"; remote '/data/parklock --duration=600 --quiet > /data/parkgate.log 2>&1 & sleep 1; echo started'
        echo; echo "## info";   remote '/data/parkctl info'
        echo; echo "## status"; remote '/data/parkctl status'
        echo; echo "## arrival";     remote '/data/parkctl sim --scenario=arrival'
        echo; echo "## obstruction"; remote '/data/parkctl sim --scenario=obstruction'
        echo; echo "## watchdog"
        remote '/data/parkctl event stall:250; sleep 0.3; /data/parkctl status; /data/parkctl fault none'
        echo; echo "## pidin"
        remote 'pidin | grep parklock; pidin -p $(pidin | awk "/parklock/ {print \$1; exit}")'
        echo; echo "## unit suite on the target"
        remote 'cd /data && ./test_core 2>/dev/null || echo "(test_core not copied - build with: make test_core && scp test_core root@'"$ip"':/data/)"'
    } 2>&1 | tee "$EVID/qnx-run.log"
}

measure() {
    ip=$(target_ip)
    say "measurement (three cases)"
    scp -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
        "$ROOT/scripts/measure.sh" "root@$ip:/data/measure.sh" >/dev/null
    remote 'sh /data/measure.sh' 2>&1 | tee "$EVID/qemu-run.log"
    say "paste the table above into RESULTS.md and commit both logs"
}

case "${1:-all}" in
    build)    preflight; build ;;
    evidence) preflight 2>/dev/null || true; evidence ;;
    measure)  preflight 2>/dev/null || true; measure ;;
    stop)     IMAGE_DIR=${IMAGE_DIR:-$HOME/qnx-images/parkgate} sh "$ROOT/build/qemu.sh" stop ;;
    all)      preflight; build; image; evidence; measure ;;
    *) echo "usage: $0 [all|build|evidence|measure|stop]" >&2; exit 2 ;;
esac
