# ParkGate RT

**A deterministic parking-gate interlock and bay-occupancy controller for QNX 8.0.**

A barrier gate is a small machine with a hard safety rule: when the beam is
blocked while the barrier is closing, the motor must reverse *now* — not after
the next GC pause, not after the log writer finishes, not "usually within a few
hundred milliseconds". ParkGate RT is a QNX-native controller that treats that
rule as a deadline, measures it on every event, and fails safe when it cannot
meet it.

It runs on QNX 8.0 (QNX Everywhere) on QEMU or a Raspberry Pi 5, exposes a real
resource manager at `/dev/parkctl`, and ships with a host-side CI harness so the
safety logic can be reviewed and tested without an RTOS license.

**Demo video:** [ParkGate RT on QNX 8.0, 2:34](https://youtu.be/JpvHQFgxsBM) — recorded on the target

![ParkGate RT architecture](docs/parkgate-architecture.png)

```
                 sensor edge (devctl)                 pulse timer (20 ms)
   parkctl / driver ──────────────► /dev/parkctl ─────────────► supervisor
                                        │  ring (lock-free)         │
                                        ▼                           │ watchdog
                                  control thread (SCHED_FIFO 62) ◄──┘
                                  1 kHz interlock + actuator
                                        │
                                        ▼
                                  status / latency counters
```

## Why this exists

Parking operators retrofit gates onto existing sites with a camera, a loop
detector and a small controller. The controller is where liability lives:

- a closing barrier that does not react to the beam fast enough hits a car or
  a person;
- a controller that stops responding leaves the gate in whatever state it was
  in, which is the worst possible state;
- a controller that closes while a vehicle is still on the loop traps it.

General-purpose Linux gateways do all of this "most of the time". The point of
QNX is not throughput, it is the guarantee that the interlock thread runs when
it must, and that a watchdog — not the application — decides what happens when
it does not. ParkGate RT is a compact, reviewable implementation of exactly
that guarantee.

## What it does

| Function | Behaviour |
|---|---|
| Safety interlock | Open on an admitted arrival; close only after the vehicle clears the loop and a 1.5 s dwell; reverse within one control period when the beam blocks a closing barrier |
| Fail-safe | A control thread that stops advancing for 3 supervisor periods (~60 ms) forces the barrier open, latches the alarm, and requires an explicit operator reset |
| Jam detection | A barrier that stops moving while closing is treated as a jam: reverse + alarm |
| Occupancy | Four bay sensors maintain an occupancy mask; an arrival is refused when the lot is full and the gate stays shut |
| Observability | Every safety reaction is timed from the sensor timestamp to the decision tick; p50/p99/max, deadline misses and cycle jitter are served over `devctl()` |
| Operator tool | `parkctl status|watch|sim|event|fault` talks to the resource manager exactly as the HMI would |

## QNX-specific mechanisms (and where to find them)

| Mechanism | File | Why it matters |
|---|---|---|
| Resource manager (`resmgr_attach`, `iofunc_func_init`, `dispatch_create_channel`) | `src/platform/pg_platform_qnx.c` | `/dev/parkctl` is a real QNX resource manager, not a socket wrapper. Any QNX client (HMI, test script, `devctl`) uses it without a library. |
| Typed `devctl()` commands (`_DIOF`/`_DIOT`, `_DEVCTL_DATA`, `SETIOV`, `_RESMGR_NPARTS`) | `src/platform/pg_platform_qnx.c`, `include/parkgate/pg_devctl.h` | One command table serves both the QNX target and the host test harness, so tests exercise the production handler. |
| Native message passing | `src/client/pg_client_qnx.c` | `parkctl` is a separate process; sensor edges arrive as `devctl()` messages. The control thread never polls a network stack. |
| Pulses + kernel timer (`SIGEV_PULSE_INIT`, `timer_create`, `MsgReceive`) | `src/platform/pg_platform_qnx.c` | The watchdog is woken by the kernel every 20 ms, not by a sleeping thread that hopes to wake up. |
| `SCHED_FIFO` priorities + `mlockall()` | `src/platform/pg_platform_qnx.c`, `src/core/pg_app.c` | Control 62, supervisor 65, resource manager 20, competing load 55. The safety path preempts everything that is not the watchdog. |
| Priority inheritance mutex (`PTHREAD_PRIO_INHERIT`) | `src/core/pg_app.c` | The resource-manager thread taking the status lock cannot priority-invert the control thread. |
| Channel + shutdown pulse | `src/platform/pg_platform_qnx.c` | `dispatch_block()` is woken by a pulse on shutdown, so the process exits cleanly instead of being killed. |
| Boot-time startup (mkqnximage snippets) | `build/snippets/` | The image starts the controller at boot and exposes it before the console login. |

The QNX evidence map — file, function, and the exact command that shows it on
the target — is in [`docs/QNX-EVIDENCE.md`](docs/QNX-EVIDENCE.md).

## Measured behaviour

Two kinds of numbers exist in this repository, and they are kept apart on
purpose:

**1. Functional results (this repository, host CI).** The same core code, the
same command handler, the same interlock, compiled with the host platform layer:

```
$ sh scripts/run-tests.sh
1118 checks, 0 failures              # unit tests
7/7 integration tests passed         # real parklock process, real command path
  ok  normal open / dwell / close cycle
  ok  obstruction while closing -> reverse, alarm, recovery
  ok  shipped obstruction scenario reverses the gate
  ok  lot full -> arrival refused, gate stays closed
  ok  control-thread stall -> watchdog -> fail-safe open -> reset
  ok  20+ safety reactions inside the 50 ms budget
```

**2. Real-time results (QNX 8.0 target).** Produced on the target by
`scripts/measure.sh`; the table is written to `RESULTS.md`. The host VM is not
a real-time platform and its latency numbers are not presented as proof of
anything — they are a functional smoke test.

The measurement itself is the argument:

```
$ ssh root@<target> /data/parkctl watch
| gate  CLOSING    [##########..........]  52%
| react p50   0.31 ms  p99   0.44 ms  max   0.61 ms ms
|       reactions 42  last 0.44 ms  deadline misses 0
```

`deadline misses` is a counter, not a marketing word: it increments whenever a
sensor-to-decision latency exceeds the 50 ms budget. The demo shows what
happens to that counter when the control thread is *not* allowed to preempt a
competing load.

## Build and run

### Host (no QNX license needed)

```bash
sh scripts/build-host.sh
./test_core
python3 tests/test_integration.py

./parklock --socket=/tmp/parkgate.sock --duration=30 &
export PARKGATE_SOCKET=/tmp/parkgate.sock
./parkctl status
./parkctl watch
./parkctl sim --scenario=obstruction
```

### QNX 8.0 target (QEMU)

```bash
# one-time: QNX Everywhere license, then
source ~/qnx800/qnxsdp-env.sh

build/qemu.sh image         # cross-compile + build QEMU image + copy binaries
ssh root@<target>           # password: root
  /data/parklock --duration=120 &
  /data/parkctl status
  /data/parkctl sim --scenario=obstruction
```

Step-by-step instructions, including the QNX Everywhere signup, the exact
QEMU options, and how to record the demo, are in
[`RUNBOOK.ko.md`](RUNBOOK.ko.md) (Korean) and
[`docs/QNX-EVIDENCE.md`](docs/QNX-EVIDENCE.md) (English).

## Repository layout

```
include/parkgate/     public headers (types, ring, bay, gate, app, devctl)
src/core/             pure logic: interlock, ring, latency, occupancy, commands
src/platform/         the only two OS-specific files (QNX / host)
src/client/           parkctl transport (open+devctl / Unix socket)
src/tools/parkctl.c   operator CLI and scenario driver
tests/                unit tests (C) and integration tests (Python)
build/                QEMU image helper, mkqnximage snippets
docs/                 architecture, QNX evidence map, codelab
RUNBOOK.ko.md        operator runbook (Korean)
SUBMISSION.md         Devpost submission text
DEMO_SCRIPT.md        three-minute demo script
REVIEW-redteam.md     adversarial review and the fixes it produced
```

## Design notes

**The safety rule is a pure function.** `pg_gate_step()` takes state, inputs
and a timestamp, and returns a command. It never calls the OS, never allocates,
and never blocks. That is why 1,100+ assertions can run on a laptop and why the
same object code can be audited line by line.

**The sensor path never blocks the driver.** Edges land in a single-producer /
single-consumer ring with release/acquire ordering. If the ring is full the
event is counted as dropped rather than stalling the resource manager; a
dropped edge is a sensor fault, not a reason to block a kernel call.

**Faults latch.** Jam and travel-timeout faults do not clear themselves. Only
`parkctl fault none` (or the HMI equivalent) returns the gate to service, and
the reset is visible in the status counters. An interlock that silently
resumes is worse than one that stays open with the alarm on.

**The watchdog is outside the thing it watches.** The supervisor runs at a
higher priority than the control thread and decides fail-safe on its own. If
the control thread is starved, crashed or stuck in a page fault, the supervisor
still runs.

## Limitations (read before judging)

- The barrier motor, beam and bay sensors are simulated in software. The
  controller's *interfaces* are real (devctl, pulses, priorities); the physical
  layer is a deterministic model with configurable travel times. A real
  deployment would put a GPIO/CAN driver behind the same resource manager.
- QEMU is not a hard real-time platform. Latency numbers from QEMU show the
  effect of QNX scheduling and the correctness of the measurement path; they
  are not a certification-grade jitter figure. A Raspberry Pi 5 run is included
  as an alternative target for the same reason.
- No ASIL/ISO 26262 claim is made. The interlock is written to be auditable,
  and the failure modes are enumerated in `docs/ARCHITECTURE.md`, but this is
  not a certified safety element.
- The video shows the QNX target; the host harness is a test aid, not the
  deliverable.

## License

Apache-2.0. See [`LICENSE`](LICENSE).
