#!/bin/sh
# Build the QNX 8.0 x86_64 binaries and run them in a QEMU target.
#
# Run this on Ubuntu (or WSL2 Ubuntu) after installing QNX SDP 8.0 through
# QNX Everywhere and sourcing the environment:
#     source ~/qnx800/qnxsdp-env.sh
#
# Usage:
#     build/qemu.sh build     # cross-compile parklock/parkctl for x86_64
#     build/qemu.sh image     # create/boot the QEMU image and copy the binaries
#     build/qemu.sh run       # (re)start the image, print the ssh command
#     build/qemu.sh stop
#
# SPDX-License-Identifier: Apache-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
IMAGE_DIR=${IMAGE_DIR:-$HOME/qnx-images/parkgate}
IMAGE_DIR_ARCH=${IMAGE_DIR}
QNX_VARIANT=${QNX_VARIANT:-gcc_ntox86_64}
SSH_IDENT=${SSH_IDENT:-$HOME/.ssh/id_ed25519.pub}
TARGET_USER=root

need() { command -v "$1" >/dev/null 2>&1 || { echo "missing: $1" >&2; exit 1; }; }

build() {
    need qcc
    cd "$ROOT"
    echo "== building for QNX (variant $QNX_VARIANT)"
    make clean >/dev/null 2>&1 || true
    make QNX_VARIANT="$QNX_VARIANT" parklock parkctl
    file parklock parkctl 2>/dev/null || true
    echo "== binaries: $ROOT/parklock $ROOT/parkctl"
}

image() {
    need mkqnximage
    need qemu-system-x86_64
    mkdir -p "$IMAGE_DIR_ARCH"
    cd "$IMAGE_DIR_ARCH"
    if [ ! -d local ]; then
        mkqnximage --type=qemu --arch=x86_64 --hostname=parkgate \
            --ssh-ident="$SSH_IDENT" --cpu=2 --ram=2G --build
    else
        mkqnximage --type=qemu --build
    fi
    mkqnximage --type=qemu --run=-h
    IP=$(mkqnximage --type=qemu --getip)
    echo "== target IP: $IP"
    sleep 3
    scp -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
        "$ROOT/parklock" "$ROOT/parkctl" "$TARGET_USER@$IP:/data/"
    echo "== binaries copied to $IP:/data"
    echo "   ssh $TARGET_USER@$IP   (password: root)"
}

run() {
    cd "$IMAGE_DIR_ARCH"
    mkqnximage --type=qemu --run=-h
    IP=$(mkqnximage --type=qemu --getip)
    echo "== target IP: $IP"
    echo "   ssh $TARGET_USER@$IP"
}

stop() { cd "$IMAGE_DIR_ARCH" && mkqnximage --type=qemu --stop; }

case "${1:-}" in
    build) build ;;
    image) build; image ;;
    run)   run ;;
    stop)  stop ;;
    *) echo "usage: $0 build|image|run|stop" >&2; exit 2 ;;
esac
