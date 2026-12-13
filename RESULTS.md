# Results

Two kinds of numbers, kept apart on purpose.

## 1. Functional verification (host CI harness)

Produced in this repository with the host platform layer, the same core code
and the same command handler that the QNX build compiles.

```
$ sh scripts/run-tests.sh
1118 checks, 0 failures

7/7 integration tests passed
  ok  baseline status and control ticks
  ok  normal open / dwell / close cycle
  ok  obstruction while closing -> reverse, alarm, recovery
  ok  shipped obstruction scenario reverses the gate
  ok  lot full -> arrival refused, gate stays closed
  ok  control-thread stall -> watchdog -> fail-safe open -> reset
  ok  20+ safety reactions inside the 50 ms budget
```

One `parkctl bench --cycles=6` run on the host VM (shared CPU, not a real-time
platform):

| metric | value |
|---|---|
| reaction latency p50 | 0.545 ms |
| reaction latency p99 | 0.975 ms |
| reaction latency max | 0.975 ms |
| deadline misses (50 ms budget) | 0 |
| cycle jitter max | 1.9 ms |

These numbers are **not** presented as real-time evidence. They show that the
measurement path works and that the functional deadline is met even on a
non-RT host; they vary with host load.

## 2. Real-time verification (QNX 8.0 target)

Run `scripts/measure.sh` on the target and paste the table here. The script
produces the markdown table itself; `RESULTS.md` is the only file that needs to
change after the run.

| control priority | stress threads | reaction p50/p99/max | deadline misses | cycle jitter max |
|---|---|---|---|---|
| 62 (rt on) | 0 | _run to fill_ | _run to fill_ | _run to fill_ |
| 62 (rt on) | 2 | _run to fill_ | _run to fill_ | _run to fill_ |
| 1 (rt off) | 2 | _run to fill_ | _run to fill_ | _run to fill_ |

What the three rows are meant to show:

- row 1: the control loop's own jitter on an idle QNX guest;
- row 2: the safety path still preempts a competing FIFO load;
- row 3: the identical code without real-time priority misses the deadline —
  which is the reason the project exists.

If row 3 does not behave as expected on your QEMU configuration (for example
because the guest has more vCPUs than the load can occupy), build the image
with fewer CPUs (`mkqnximage --cpu=1`) and repeat. Record what you actually
measured; do not adjust the numbers.

## 3. Environment

| item | value |
|---|---|
| QNX SDP | 8.0 (QNX Everywhere, non-commercial) — fill in build id from `uname -a` |
| target | QEMU x86_64 (`mkqnximage --type=qemu`), _n_ vCPU, _n_ MB RAM — fill in |
| toolchain | `qcc -V gcc_ntox86_64` — fill in exact version from `qcc -V` |
| host | Ubuntu _version_ (WSL2) — fill in |
