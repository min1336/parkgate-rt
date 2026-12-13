#!/bin/sh
# Run the whole host verification suite (unit + integration).
# SPDX-License-Identifier: Apache-2.0
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

sh scripts/build-host.sh
echo
echo "== unit tests"
./test_core
echo
echo "== integration tests (real parklock process, real command path)"
python3 tests/test_integration.py
