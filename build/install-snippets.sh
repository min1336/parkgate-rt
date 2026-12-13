#!/bin/sh
# Install ParkGate RT boot snippets into a mkqnximage image directory and
# rebuild, so the controller starts with the system instead of by hand.
#
#   build/install-snippets.sh ~/qnx-images/parkgate
#
# SPDX-License-Identifier: Apache-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DIR=${1:-$HOME/qnx-images/parkgate}

[ -d "$DIR/local" ] || { echo "not a mkqnximage directory: $DIR" >&2; exit 1; }
mkdir -p "$DIR/local/snippets"
for f in system_files.custom post_start.custom; do
    sed "s|@ROOT@|$ROOT|g" "$ROOT/build/snippets/$f" > "$DIR/local/snippets/$f"
done
echo "installed snippets in $DIR/local/snippets"
cd "$DIR"
mkqnximage --type=qemu --build
echo "rebuild done; boot with: mkqnximage --type=qemu --run -h"
