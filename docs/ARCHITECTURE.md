# Architecture

## 1. Context

```
   ANPR / cloud admission ──┐
                            │  (arrival decision, out of scope for this repo)
   loop detector ───────────┤
   safety beam ─────────────┼──► /dev/parkctl ──► interlock ──► gate motor
   4 bay sensors ───────────┘        │                        └► alarm
                                     ▼
                              status / counters ──► HMI, parkctl, logs
```

ParkGate RT owns the part that must not be late: turning sensor edges into
motor commands, and deciding what to do when it cannot. Admission policy,
payment and the camera pipeline are deliberately outside its boundary; they
publish an "arrival" event and read occupancy.

## 2. Processes and threads

| Entity | Where | Policy / priority | Responsibility |
|---|---|---|---|
| `parklock` main thread | `pg_platform_qnx.c` | default (20 while serving) | Owns the channel, dispatch loop, `devctl()` handler |
| control thread | `pg_app_control_loop()` | `SCHED_FIFO` 62 | 1 kHz tick: drain events, step the interlock, publish status |
| supervisor thread | `pg_app_supervisor_loop()` | `SCHED_FIFO` 65 | 20 ms pulse timer; watchdog; fail-safe decision |
| stress threads (`--stress=N`) | `pg_app_stress_loop()` | `SCHED_FIFO` 55 | Competing CPU load used to demonstrate preemption |
| `parkctl` | separate process | default | Operator CLI; sends events and reads status through `devctl()` |

The supervisor is higher priority than the control thread on purpose: the thing
that decides "the controller is dead" must not be blocked by the controller.

## 3. Event path

1. A sensor edge is turned into `pg_event_t` by the driver (or by `parkctl sim`
   for the demo) and sent with `devctl(fd, PG_DCMD_PUSH_EVENT, &ev, sizeof ev, ...)`.
2. The resource-manager thread validates the command and calls
   `pg_app_push()`. The event is copied into a single-producer / single-consumer
   ring (`head`/`tail` with release/acquire ordering). The producer never blocks.
3. On the next 1 kHz tick the control thread drains the ring, updates occupancy,
   and calls `pg_gate_step()`.
4. `pg_gate_step()` returns a command (`open`, `close`, `reverse`, `failsafe`)
   and moves the simulated barrier toward its target using the configured travel
   time. It records the reaction latency: `decision_time - event.t_ns`.
5. `pg_app_status()` is computed on demand under a priority-inheritance mutex and
   returned to any client that asks.

Event timestamps are taken by the sender (`CLOCK_MONOTONIC`). On QNX the
monotonic clock is system-wide, so a timestamp from a driver process is directly
comparable with the controller's clock. If a client sends `t_ns = 0` the
controller stamps the event at receipt, which is the conservative case (it can
only under-report the latency).

## 4. Interlock state machine

```
                 arrival & bay free
      CLOSED ─────────────────────► OPENING ──(position 1000)──► OPEN
        ▲                              ▲                          │
        │                              │                    loop clear
        │                       beam blocked                  + dwell 1.5 s
        │                              │                          ▼
        │                         OBSTRUCTED ◄──beam blocked── CLOSING
        │                              │                          │
        └────(position 0)──────────────┘                          │
                                                                   │
   any state ── watchdog / jam / travel timeout ──► FAULT (open + alarm, latched)
```

Rules encoded in `src/core/pg_gate.c`:

| Rule | Statement | Test |
|---|---|---|
| R1 | A blocked beam while closing reverses the motor on the same tick the event is consumed | `test_gate_obstruction` |
| R2 | Fail-safe input (watchdog, jam, operator) drives the gate open, raises the alarm and outranks every other rule | `test_gate_failsafe_and_timeout` |
| R3 | The gate never closes while the beam is blocked or a vehicle is on the loop | `test_gate_obstruction` |
| R4 | A barrier that stops moving while closing is a jam: reverse + alarm | `pg_gate_step()` (jam branch) |
| R5 | A travel that exceeds its budget is a fault, not a hang | `test_gate_failsafe_and_timeout` |

Faults latch. `pg_gate_clear_fault()` is the only path back to service, and it
is reachable only through `PG_DCMD_SET_FAULT` with `fault = 0` or
`PG_DCMD_RESET`.

## 5. Timing model

- Control period: `1 / tick_hz`, default 1 ms. The loop sleeps on absolute
  deadlines (`clock_nanosleep(..., TIMER_ABSTIME, ...)`) so a late tick does not
  shift every later tick.
- Reaction latency: event timestamp → the tick that changes the gate command.
  Budget: **50 ms** (`--deadline-ms`), i.e. 50 control periods. The budget is a
  declared property of the system, not a measurement result; every sample above
  it increments `deadline_misses`.
- Watchdog: three consecutive supervisor periods without a control tick
  (3 × 20 ms ≈ 60 ms) → `PG_FAULT_WATCHDOG` → gate opens.
- Cycle jitter: `actual_tick_time - expected_tick_time`, reported as a maximum
  and as a percentile in the summary.

Worst-case reaction latency is bounded by:

```
t_reaction ≤ t_queue + t_period + t_step
```

where `t_queue` is time waiting for the resource-manager thread to enqueue the
event (bounded by its own priority), `t_period` is one control period, and
`t_step` is the interlock computation (microseconds, no allocation, no I/O).
Under QNX the control thread preempts lower-priority work, so `t_queue` and
`t_period` do not degrade with competing load — which is the property the
measurement script demonstrates by running the same workload with the control
thread at priority 62 and at priority 1.

## 6. Failure modes and what detects them

| Failure | Detection | Response | Recovery |
|---|---|---|---|
| Control thread starved/crashed | supervisor sees no tick for 3 periods | fail-safe open + alarm | operator reset |
| Beam blocked while closing | obstruction event during `CLOSING` | reverse on next tick | automatic once clear and open |
| Beam stuck blocked at a closed gate | obstruction event at position 0 | gate held closed, no open | automatic when clear |
| Barrier physically jammed | no movement for `jam_ms` while closing | reverse + alarm (latched) | operator reset |
| Motor/travel too slow | travel time > `travel_timeout_ms` | fail-safe open (latched) | operator reset |
| Event burst | ring depth reaches capacity | event dropped and counted; sensor fault visible in counters | automatic; driver must retry |
| Client sends garbage | `pg_devctl()` length/command validation | `EINVAL` / `ENOSYS`, controller unaffected | — |
| Lost sensor heartbeat | not implemented (see limitations) | — | — |

## 7. Concurrency and memory

- The control path performs no allocation, no file I/O and no unbounded loops
  over client data. `mlockall(MCL_CURRENT | MCL_FUTURE)` keeps its pages resident.
- The only lock on the hot path is the status mutex, held for the duration of
  one `pg_gate_step()` and a few counter updates. It is created with
  `PTHREAD_PRIO_INHERIT`, so a low-priority status reader cannot block the
  control thread for longer than its own critical section.
- The ring is lock-free for one producer and one consumer; `parkctl` is the only
  producer in the demo, but a real driver would be the producer and the same
  invariant holds.
- Status is a fixed-size POD struct with an explicit reserved word, so the wire
  layout is identical on 32-bit and 64-bit targets and in the Python test client.

## 8. Command interface

| Command | Direction | Payload | Reply |
|---|---|---|---|
| `PG_DCMD_GET_STATUS` | get | — | `pg_status_t` |
| `PG_DCMD_GET_INFO` | get | — | `pg_info_t` |
| `PG_DCMD_PUSH_EVENT` | set | `pg_event_t` | — |
| `PG_DCMD_SET_FAULT` | set | `pg_fault_cmd_t` | — |
| `PG_DCMD_RESET` | none | — | — |

On QNX these are `devctl()` commands on `/dev/parkctl` with `_DIOF` / `_DIOT` /
`_DION` encodings. In the host build the same numbers travel over a Unix socket
with an 8-byte header. `pg_devctl()` implements the command table once; both
transports call it. That is why the host integration tests are meaningful even
though they are not running on QNX.

## 9. Boot integration

`build/snippets/system_files.custom` installs the binaries into `/system/bin`
(read-only system partition) and `build/snippets/post_start.custom` starts the
controller at the end of `startup.sh`, then waits for `/dev/parkctl` to appear.
`build/install-snippets.sh` substitutes the build path and rebuilds the image
with `mkqnximage`.

## 10. Porting to real hardware

The simulated sensor/actuator is the only fictional part. A real port replaces
it with a driver process that:

1. registers a resource manager (or a `devctl`-compatible interface) for the
   GPIO/CAN hardware;
2. timestamps edges with `ClockTime()`/`clock_gettime(CLOCK_MONOTONIC)`;
3. sends `pg_event_t` to `/dev/parkctl` exactly as `parkctl` does;
4. consumes `open`/`close`/`reverse` commands from the status/command path and
   drives the motor relay and beam input.

Because the interlock and the command interface do not change, the same tests
and the same measurement script apply.
