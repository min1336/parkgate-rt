# Evidence folder

| File | Produced by | Status |
|---|---|---|
| `host-build.log` | `sh scripts/build-host.sh` | committed, reproduced in this environment |
| `host-unit-tests.log` | `./test_core` | committed, 1,118 checks |
| `host-integration-tests.log` | `python3 tests/test_integration.py` | committed, 7/7 |
| `build-qnx.log` | `make 2>&1 \| tee evidence/build-qnx.log` on the QNX SDP host | **to be produced by the submitter** |
| `qemu-run.log` | `/data/measure.sh` output, or the target's console log | **to be produced by the submitter** |
| `trace.txt` | `traceprinter` after `tracelogger` (optional) | **to be produced by the submitter** |

Rules: never invent a log. If a QNX run fails, commit the failure and fix the
cause; a real failing log is worth more than a fabricated passing one, and a
fabricated benchmark is grounds for disqualification.
