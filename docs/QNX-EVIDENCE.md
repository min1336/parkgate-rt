# Evidence of QNX 8.0 use

Judges are asked to check that a project *builds for or runs on* QNX 8.0, not
that QNX is named in a README. This file is the shortest path to that check.

Everything below is reproducible from the repository. Nothing in this file
claims a result that is not produced by a command in it.

## 1. What makes this a QNX project

| QNX facility | Where it is used | What a reviewer can see |
|---|---|---|
| Resource manager (`resmgr_attach`, `iofunc_func_init`, `dispatch_create_channel`) | `src/platform/pg_platform_qnx.c`, `pg_platform_serve()` | `/dev/parkctl` exists in the target's path namespace; `parkctl status` works as an ordinary client |
| `devctl()` with `_DIOF`/`_DIOT`/`_DION` | `include/parkgate/pg_devctl.h`, `pg_io_devctl()` | Commands are typed and direction-checked; the handler builds replies with `_DEVCTL_DATA` / `SETIOV` / `_RESMGR_NPARTS` |
| Native message passing (`open` + `devctl`, `ConnectAttach`, `MsgSendPulse`) | `src/client/pg_client_qnx.c`, `pg_platform_qnx.c` | `parkctl` and `parklock` are separate processes; every sensor edge is a kernel-mediated message |
| Pulses + kernel timer (`SIGEV_PULSE_INIT`, `timer_create`, `MsgReceive`) | `pg_platform_wait_supervisor()` | The supervisor blocks in `MsgReceive` and is woken by a 20 ms timer pulse |
| `SCHED_FIFO` + priorities | `pg_set_priority()`, `pg_app_control_loop()` | `pidin -p <pid>` shows the control thread at priority 62 and the supervisor at 65 (or 63 on an image that caps unprivileged priorities at 63 — `pg_set_priority()` clamps to `sched_get_priority_max()` and prints a notice, so the supervisor still outranks the control thread) |
| Priority inheritance | `pg_app_init()` (`PTHREAD_PRIO_INHERIT`) | The status mutex does not priority-invert the control thread |
| `mlockall()` | `pg_lock_memory()` | No page faults in the control loop |
| Boot-time startup (`mkqnximage` snippets) | `build/snippets/`, `build/install-snippets.sh` | The controller starts from the image's `startup.sh`, before login |
| QNX toolchain / build files | `Makefile` (`qcc`, `-V gcc_ntox86_64`) | Cross-compiled ELF for `x86_64-pc-nto-qnx8.0.0` |

The host build exists so the safety logic can be tested on a laptop. It is not
the deliverable, and `src/platform/pg_platform_host.c` says so at the top.

## 2. Build evidence

On Ubuntu 22.04/24.04 (or WSL2 Ubuntu) with QNX SDP 8.0 installed:

```bash
source ~/qnx800/qnxsdp-env.sh
cd parkgate-rt
make clean
make QNX_VARIANT=gcc_ntox86_64 2>&1 | tee evidence/build-qnx.log
file parklock parkctl
```

Expected, and what to look for:

- `file parklock` on a QNX target build shows the QNX dynamic loader
  (`interpreter /usr/lib/ldqnx-64.so.2`). If it shows
  `/lib64/ld-linux-x86-64.so.2`, you built a host binary and the `-V` variant is
  missing.
- `qcc -V` lists the installed variants. If `gcc_ntox86_64` is not listed, use
  the closest x86_64 variant printed by `qcc -V` and pass it as `QNX_VARIANT`.
- The build log must contain no `-D__linux__`; `_QNX_SOURCE` is defined by the
  Makefile.

Archive the log at `evidence/build-qnx.log` and commit it. A build log is the
first thing a reviewer checks.

## 3. Runtime evidence on the target

Boot the image and copy the binaries (see `RUNBOOK.ko.md` or `build/qemu.sh`):

```bash
# on the QNX target
uname -a
# QNX ... 8.0.0 ... x86_64

/data/parklock --duration=120 --quiet > /data/parkgate.log 2>&1 &
ls -l /dev/parkctl
# crw-rw-rw- ... /dev/parkctl          <- the resource manager attached

/data/parkctl info
# ParkGate RT 1.0.0 on qnx (1000 Hz, 4 bays, rt=on)

/data/parkctl status
# gate CLOSED, 4/4 bays free, fail-safe none

/data/parkctl sim --scenario=obstruction
# gate opens, closes, reverses on the beam, recovers

pidin | grep parklock          # note the PID in the first column
pidin -p <pid>
# thread priorities: control 62, supervisor 65, main 20
```

The unit suite also runs on the target itself (it has no platform dependency):

```bash
make QNX_VARIANT=gcc_ntox86_64 test_core && ./test_core
# 1118 checks, 0 failures
```

For the watchdog:

```bash
/data/parkctl event stall:250     # control thread blocked for 250 ms
/data/parkctl status              # fail-safe: watchdog, alarm ON, gate OPEN
/data/parkctl fault none          # operator reset
```

`pidin` output and the status screen are the two screenshots to capture for the
submission and the video.

## 4. Measurement evidence

```bash
/data/measure.sh
```

This runs three cases — (priority 62, no load), (62, 2 hogs), (priority 1, 2
hogs) — and prints a markdown table. Paste it into `RESULTS.md`. The third row
is the argument for QNX: the same code, the same workload, only the priority
changes, and the safety deadline stops being met.

## 5. Kernel trace (optional, strongest single artifact)

QNX can record the actual message and scheduling activity:

```bash
tracelogger -w &
/data/parkctl bench --cycles=3
tracelogger -s
traceprinter > /data/trace.txt
```

`trace.txt` contains `MsgSend`/`MsgReceive`/`SIGEV_PULSE` events between
`parkctl` and `parklock`, plus the control thread's scheduling. Trim it to the
few hundred lines around one obstruction reaction and commit it under
`evidence/`. If `traceprinter` is not installed in your image, skip this step;
the project does not depend on it.

## 6. What is still simulated

The barrier motor, safety beam and bay sensors are model code. The controller's
OS interfaces (resource manager, devctl, pulses, priorities, watchdog) are real.
`docs/ARCHITECTURE.md` §10 describes the driver that would replace the model on
real hardware; the interlock, command interface and tests do not change.
