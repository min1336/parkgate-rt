# Devpost submission — copy/paste text

Fill the links marked `TODO` after the repository and video exist, then
paste the sections below into the Devpost form. Everything else is final.

- **Project name:** ParkGate RT
- **Tagline:** A deterministic parking-gate interlock for QNX 8.0
- **Category:** Automotive & Mobility
- **Repository:** https://github.com/min1336/parkgate-rt
- **Video:** `TODO: https://youtu.be/<id>` (public, under 3 minutes)
- **Codelab (bonus):** https://github.com/min1336/parkgate-rt/blob/main/docs/CODELAB.md
- **Built with:** C, QNX 8.0, QNX SDP 8.0, QEMU, POSIX threads, resource manager, devctl, pulses, mkqnximage

---

## Description

### What it is

ParkGate RT is a QNX 8.0 controller for a parking barrier gate. It turns sensor
edges (loop detector, safety beam, four bay sensors) into motor commands under a
declared 50 ms safety deadline, publishes occupancy and live timing statistics
through a real resource manager at `/dev/parkctl`, and fails safe when its own
control thread stops running.

It is the part of a parking system that a general-purpose gateway cannot
honestly promise: that a closing barrier reverses *now* when the beam is
blocked, and that a controller which stops responding opens the gate instead of
leaving it in whatever state it was in.

### How it uses QNX 8.0 (reviewer map)

| QNX facility | File / function | What to look at |
|---|---|---|
| Resource manager | `src/platform/pg_platform_qnx.c` → `pg_platform_serve()` | `dispatch_create_channel()`, `resmgr_attach("/dev/parkctl")`, `iofunc_func_init()` |
| Typed `devctl()` | same file → `pg_io_devctl()` | `_DEVCTL_DATA`, `SETIOV`, `_RESMGR_NPARTS`, `_DIOF/_DIOT` in `include/parkgate/pg_devctl.h` |
| Native message passing | `src/client/pg_client_qnx.c` | `open()` + `devctl()`; `parkctl` is a separate process |
| Pulses and kernel timer | `pg_platform_wait_supervisor()` | `SIGEV_PULSE_INIT`, `timer_create`, `MsgReceive` — the supervisor sleeps in the kernel, it does not poll |
| `SCHED_FIFO` priorities | `pg_set_priority()`, `src/core/pg_app.c` | control 62, supervisor 65, resource manager 20, competing load 55 |
| Priority inheritance | `pg_app_init()` | status mutex created with `PTHREAD_PRIO_INHERIT` |
| `mlockall()` | `pg_lock_memory()` | control thread never page-faults |
| Boot integration | `build/snippets/`, `build/install-snippets.sh` | binaries installed in `/system/bin`, started from the image's `startup.sh` |
| QNX toolchain | `Makefile` | `qcc -V gcc_ntox86_64`, `_QNX_SOURCE` |

The full evidence map, with the commands that produce each artifact, is in
`docs/QNX-EVIDENCE.md`.

### What it does

- **1 kHz interlock.** Open on an admitted arrival; close only after the loop
  clears and a 1.5 s dwell; reverse on the tick after the beam is blocked.
- **Watchdog.** Three 20 ms supervisor periods without a control tick → gate
  driven open, alarm latched, operator reset required.
- **Jam and travel-timeout detection.** A barrier that stops moving while
  closing, or a travel that exceeds its budget, is a latched fault.
- **Occupancy.** Four bay sensors maintain a mask; an arrival is refused when
  the lot is full and the gate stays shut.
- **Measurement, not adjectives.** Every safety reaction is timed from the
  event timestamp to the decision tick. `p50`, `p99`, `max`, deadline misses and
  cycle jitter are served to any client.

### Why QNX, specifically

The safety rule is a deadline, and a deadline is only meaningful if the thread
that must meet it can preempt everything else. The demo runs the same binary,
the same workload and the same sensor script twice; the only difference is the
control thread's priority. At priority 62 a competing FIFO hog cannot delay the
interlock; at priority 1 the deadline is missed. That is not a benchmark trick —
it is the property the product is bought for.

`docs/ARCHITECTURE.md` states the timing model, the worst-case bound
(`t_queue + t_period + t_step`) and the failure modes the design detects.

### Verification (honest numbers)

- **1,118 unit assertions** pass on the host build; the suite covers the ring
  buffer, occupancy, percentile maths, every interlock rule and the watchdog.
- **7/7 integration tests** pass against the real `parklock` process over its
  real command path, including beam reverse, lot-full refusal and watchdog
  fail-safe.
- **QNX target run:** the video shows the build, `uname -a` (QNX 8.0), the
  resource manager at `/dev/parkctl`, `pidin` thread priorities, the obstruction
  reaction and the watchdog. Timing numbers are produced on the target by
  `scripts/measure.sh` and recorded in `RESULTS.md`.

The barrier and sensors are simulated in software; the OS interfaces are real.
No ASIL or certification claim is made, and the README says so.

### Challenges

- **Integer travel time.** Stepping the barrier by whole position units per tick
  made a 600 ms travel take 1000 ms. The unit tests caught it; the fix keeps a
  sub-step remainder so travel time is exact at any tick rate.
- **Faults that clear themselves.** The first version cleared an internal fault
  on the next tick and resumed service. That is exactly the behaviour an
  interlock must not have; faults now latch until an explicit reset.
- **A watchdog the status can't see.** The fail-safe flag was published from the
  wrong field, so a watchdog trip was invisible until the next control tick.
  Fixed by publishing the atomic fault state.
- **Wire layout.** The status struct gained an explicit reserved word so the
  Python test client and a 64-bit target agree on the layout.

`REVIEW-redteam.md` lists the full review, including the weaknesses that were
accepted and documented instead of fixed.

### What's next

- Replace the simulated sensor/actuator with a GPIO/CAN driver behind the same
  `devctl` interface (`docs/ARCHITECTURE.md` §10).
- Add a security policy (`secpol`) so only the HMI and the maintenance role can
  issue gate commands; today any client on the target can, which is fine for a
  demo and not fine for a site.
- Sensor heartbeat supervision, and a two-gate lane with a shared admission
  queue.

### Bonus: Best Codelab / Tutorial

`docs/CODELAB.md` is a 45-minute, self-contained tutorial: install QNX Everywhere
and SDP 8.0, boot a QEMU target, build a resource manager with a `devctl`
counter, hit the classic "dispatch_block stops my control loop" bug, fix it with
a dispatch thread plus a `SCHED_FIFO` control thread and a pulse-driven
supervisor, then measure the difference. It ends with a pitfall table taken from
the mistakes made while building this project.

---

## "Try it out" instructions (Devpost field)

The repository builds two ways:

```bash
# host (no QNX licence): functional verification
sh scripts/run-tests.sh

# QNX 8.0 target
source ~/qnx800/qnxsdp-env.sh
build/qemu.sh image
ssh root@<target>
  /data/parklock --duration=180 &
  /data/parkctl watch
  /data/parkctl sim --scenario=obstruction
```

`RUNBOOK.ko.md` (Korean) and `docs/QNX-EVIDENCE.md` (English) have the
step-by-step version, including the QNX Everywhere signup.

## Submission-period statement

ParkGate RT was created during the QNX Global Hackathon submission period
(November 2 – December 15, 2026); the commit history in the repository starts in
December 2026. No prior version of this project exists.
