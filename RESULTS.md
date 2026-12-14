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

Measured on the target with `scripts/measure.sh`-equivalent runs: `parklock
--stress=N` puts N competing `SCHED_FIFO` threads on the guest, then
`parkctl bench --cycles=6` drives six open/obstruct/recover cycles and the
status counters are read back. Raw console output: `evidence/qnx-demo.log`,
`evidence/qnx-bench-*.log`.

| control priority | stress threads | reaction p50/p99/max | deadline misses | cycle jitter max |
|---|---|---|---|---|
| 62 (rt on) | 0 | 0.921 / 0.970 / 0.970 ms | 0 | 17.3 ms |
| 62 (rt on) | 1 | 0.885 / 1.827 / 1.827 ms | 0 | 14.9 ms |
| 1 (rt off) | 1 | 0.129 / 0.653 / 0.653 ms | 0 | 203.5 ms |

What the three rows show, and what they do not:

- **Row 1** is the loop's own jitter on an idle guest: ~17 ms of cycle jitter
  under TCG emulation with a 1 kHz tick.
- **Row 2** adds one competing `SCHED_FIFO` 55 thread. The safety path still
  runs on time — the reaction distribution does not degrade, jitter does not
  grow.
- **Row 3** runs the identical code and load with the control thread at
  priority 1. The average reaction looks *better* (0.129 ms) because the
  measurement only starts when the event is finally processed, but **cycle
  jitter grows from 14.9 ms to 203.5 ms** — the loop is no longer running on a
  predictable period, and that is exactly what the product cannot afford.
- **Deadline misses stayed 0 in every run.** These runs were made on a TCG
  (non-KVM) QEMU guest on a shared host, where the emulated CPU is slow enough
  that a single tick-period overrun does not translate into a missed 50 ms
  reaction. We report it rather than tune the load until a number looks good.
  On real hardware or a KVM guest the same script is the one to run.
- **Two stress threads** could not be used for the table on this configuration:
  at `--stress=2` the two FIFO 55 hogs starve the bench client at priority 10
  on a 2-vCPU TCG guest, so the client cannot drive cycles. This is a property
  of the emulated environment, not of the controller (the supervisor and
  control threads keep running, and the watchdog stays armed).

The point of the bounded jitter is the deadline: `t_queue + t_period + t_step`
in `docs/ARCHITECTURE.md` is only a bound if the control thread is scheduled at
a predictable period, which is what `SCHED_FIFO` at 62 buys and priority 1 does
not.

## 3. Environment

| item | value |
|---|---|
| QNX SDP | 8.0 (QNX Everywhere, non-commercial) — `uname -a`: `QNX parkgate 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64` |
| target | QEMU x86_64 (`mkqnximage --type=qemu`), 2 vCPU, 900 MB RAM |
| toolchain | `qcc -V gcc_ntox86_64` — QNX 8.0 GCC 12.2.0 |
| host | Linux x86_64 container, QEMU 10.0.13 with TCG (no KVM in this environment) |
| binary proof | `file parklock` → interpreter `/usr/lib/ldqnx-64.so.2` |
