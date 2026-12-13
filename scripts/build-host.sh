#!/bin/sh
# Build ParkGate RT for the host CI harness with whatever C compiler exists.
# QNX target builds use ./Makefile with qcc instead (see RUNBOOK.ko.md).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

if [ -n "${CC:-}" ]; then
    :
elif command -v cc >/dev/null 2>&1; then
    CC=cc
elif command -v gcc >/dev/null 2>&1; then
    CC=gcc
elif command -v clang >/dev/null 2>&1; then
    CC=clang
elif [ -x /workspace/.local/lib/python3.12/site-packages/ziglang/zig ]; then
    CC="/workspace/.local/lib/python3.12/site-packages/ziglang/zig cc"
else
    echo "no C compiler found; install gcc/clang or set CC" >&2
    exit 1
fi

CFLAGS="-std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter -I$ROOT/include -I$ROOT/src/platform"
CORE="$ROOT/src/core/pg_ring.c $ROOT/src/core/pg_lat.c $ROOT/src/core/pg_bay.c \
      $ROOT/src/core/pg_gate.c $ROOT/src/core/pg_app.c $ROOT/src/core/pg_devctl.c \
      $ROOT/src/core/pg_scenario.c"
PLATFORM="$ROOT/src/platform/pg_platform_host.c"
CLIENT="$ROOT/src/client/pg_client_host.c"

cd "$ROOT"
# shellcheck disable=SC2086
$CC $CFLAGS -o parklock src/parklock.c $CORE $PLATFORM -pthread
# shellcheck disable=SC2086
$CC $CFLAGS -o parkctl src/tools/parkctl.c $ROOT/src/core/pg_scenario.c $ROOT/src/core/pg_gate.c $CLIENT -pthread
# shellcheck disable=SC2086
$CC $CFLAGS -o test_core tests/test_core.c $CORE -pthread
echo "built: $ROOT/parklock $ROOT/parkctl $ROOT/test_core (CC=$CC)"
