# Red-team review

Reviewed 2026-12-12 against the official QNX Global Hackathon rules and the four
judging criteria. Four adversarial roles: a judge who has 10 minutes, a QNX
engineer who has to sign off on the resource manager, a functional-safety
reviewer who is paid to find the state that kills someone, and an attacker who
has a shell on the target.

Every "found" item below is either fixed in this repository or explicitly
accepted with a reason. The fixed ones include the test that caught them.

---

## 1. Blocking defects (would fail the submission)

| # | Finding | Evidence | Fix |
|---|---|---|---|
| 1 | The project would not compile or run on QNX in this environment — no SDP, no `qcc`, no QEMU | environment check | Everything except the QNX run is delivered; `RUNBOOK.ko.md` §1–6 makes the remaining step a copy-paste. The submission must not claim a QNX run until the user's log exists. `RESULTS.md` keeps the QNX rows empty on purpose. |
| 2 | A judge could read "QNX" in the README and find only portable C | rule: *"not merely that QNX 8.0 is named in the README"* | `docs/QNX-EVIDENCE.md` maps every QNX call to a file and function; `pidin`, `ls -l /dev/parkctl`, `uname -a` are the runtime artifacts; `evidence/build-qnx.log` is the build artifact |
| 3 | Three links are still placeholders (repository, video, codelab) | Devpost form | `SUBMISSION.md` marks them `TODO` and nothing else is left to fill; the form must not be submitted before they are real |

## 2. Defects found by testing and fixed

### 2.1 A 600 ms barrier took 1000 ms (high)

`gate_move()` computed whole position units per tick:
`step = 1000 * dt / (600 ms)` → 1 unit/ms at a 1 ms tick, so a 600-unit travel
took 600 ticks... except the first tick had `dt = 0`, and truncation accumulated.
The unit suite reported 22 failures (`g.position (701) != PG_POS_OPEN`), which is
exactly what tests are for.

**Fix:** keep a sub-step remainder (`move_frac`) and carry it across ticks, so
travel time is exact at any tick rate: 600 ms means 600 ms.

### 2.2 An internal fault cleared itself (critical)

After a travel timeout the gate entered `FAULT` and then, on the next tick,
the "cleared fault" branch reset it to `OPENING` and resumed service. A jam or a
slow motor would self-heal into a moving barrier.

**Fix:** internal faults latch. `pg_gate_step()` returns early while
`state == FAULT` and only `pg_gate_clear_fault()` (operator reset) leaves it.
Test: `test_gate_failsafe_and_timeout`.

### 2.3 The watchdog was invisible to clients (high)

`pg_app_status()` published `gate.fault`, but the supervisor sets the atomic
`fail_safe` flag. Until the next control tick the status said "healthy" while
the watchdog had already tripped.

**Fix:** publish `atomic fail_safe`, falling back to the latched gate fault.
Test: `test_watchdog`, and the integration test that waits for
`fault == watchdog && alarm == 1`.

### 2.4 The Python client and the C struct disagreed on layout (high)

`pg_status_t` had 11 `uint32_t` fields (44 bytes) followed by `uint64_t`, which
the C compiler pads to 48. The test client used a packed 44-byte layout, so every
value after `rt_enabled` was read from the wrong offset.

**Fix:** an explicit `reserved0` field, documented as wire padding; the test
client uses `<12I11Q`. This is the kind of bug that makes a demo look broken
for no visible reason.

### 2.5 `parkctl bench --cycles=3` ran 6 cycles (medium)

`strncmp(argv[i], "--cycles=", 8)` compared only 8 characters, so the comparison
failed and the default was used.

**Fix:** compare 9 characters; the argument is now honoured.

### 2.6 The resource-manager thread had no priority (medium)

`PG_PRIO_RESMGR` was defined and never used; the dispatch thread inherited the
default priority, so the bound on `t_queue` in `docs/ARCHITECTURE.md` §5 was not
actually implemented.

**Fix:** `pg_set_priority(PG_PRIO_RESMGR, 1)` after `resmgr_attach()`. It sits
below the control loop and above ordinary work.

### 2.7 Ring overflow semantics were misdescribed (low)

The test asserted that a full ring overwrites the oldest event. It does not: the
producer drops the *newest* event and counts it.

**Fix:** test corrected and the policy documented — a dropped edge must be
visible as a sensor fault, never silently overwrite history.

### 2.8 Internal trips polluted the latency history (medium)

A reverse command caused by a jam (no beam event) was timed against the last
obstruction timestamp, producing multi-second samples and false deadline misses —
which would quietly undermine the one number the project rests on.

**Fix:** a sample is recorded only when a real edge is pending, the pending edge
is cleared when consumed, and a stale edge older than 1 s is dropped.

### 2.9 The host server served one client at a time (high for the demo)

`pg_platform_serve()` accepted a connection and stayed inside it. With
`parkctl watch` holding one connection, `parkctl sim` in another terminal
blocked forever — the exact two-pane setup the demo uses.

**Fix:** one detached thread per accepted client. On QNX this problem does not
exist (the dispatch layer serves all clients from one loop, and the handlers do
not block). Test: `test_obstruction_scenario` drives the simulator while polling
status from a second connection.

### 2.10 The demo's obstruction scenario never reached the closing gate (high)

The scenario placed the beam event 2.6 s after the loop cleared; with a 1.5 s
dwell and an 0.8 s travel, the gate had already closed. The demo would have
shown an alarm-free gate and no reversal.

**Fix:** the beam event is now 1.8 s after the loop clear — 300 ms into the
closing travel — and an integration test asserts that the shipped scenario
actually raises the alarm and produces a second reaction.

## 3. Design reviews

### 3.1 QNX engineer's questions

| Question | Answer in the code |
|---|---|
| Does `devctl()` validate lengths? | `pg_devctl()` checks `inlen`/`*outlen` before touching anything; bad commands get `EINVAL`/`ENOSYS` |
| Can a client corrupt the reply buffer? | The handler writes to `_DEVCTL_DATA(msg->o)` and sets `msg->o.nbytes`; `msg_max_size` is 4096, larger than any reply |
| Can the resource manager be blocked by a client? | No blocking call in the handler; the ring push is lock-free and bounded |
| Is there priority inversion? | The only hot-path mutex is `PTHREAD_PRIO_INHERIT`; no other lock is taken by the control thread |
| Does the control loop allocate? | No `malloc` in `pg_app_tick()`; `mlockall()` keeps pages resident |
| Is the shutdown path clean? | `MsgSendPulse()` wakes `dispatch_block()`, threads see `stop` and join |
| Does the code build as C11 on QNX? | `-std=gnu11`, `_QNX_SOURCE`; no compiler-specific extensions outside `<stdatomic.h>` |

### 3.2 Safety reviewer's scenarios

| Scenario | Result | Where |
|---|---|---|
| Beam blocked mid-close | reverse on the next tick, alarm, no close until clear | `test_gate_obstruction` |
| Beam blocked at a closed gate | gate stays closed, state `OBSTRUCTED`, recovers to `CLOSED` | same |
| Beam clears only after the gate is fully open | alarm clears, `reverse_latched` clears, normal dwell resumes | same |
| Control thread starved 250 ms | watchdog → open + alarm, latched | `test_watchdog`, integration `test_watchdog_failsafe` |
| Lot full, car arrives | arrival refused, gate stays closed | `test_app_full_lot` |
| Motor jams while closing | no movement for 400 ms → reverse + alarm | jam branch in `pg_gate_step()` |
| Travel exceeds 4 s | fault → open + alarm | `test_gate_failsafe_and_timeout` |
| Gate already open, beam blocked | stays open, no spurious alarm | `test_gate_obstruction` |

### 3.3 Attacker with a shell on the target

| Attack | Result | Status |
|---|---|---|
| Any user runs `parkctl fault none` and resumes a failed gate | allowed | **accepted** for the demo; production needs `secpol`/`procmgr_ability` (documented in `ARCHITECTURE.md` §10 and SUBMISSION "what's next") |
| Any client floods `PUSH_EVENT` | ring drops events, counted; control loop unaffected | mitigated by design |
| Any client floods `GET_STATUS` | status takes the mutex and sorts 4096 samples per call | **accepted**: a local DoS at worst; rate-limiting is an HMI concern |
| Client sends a 1 MB devctl | `msg_max_size` 4096, handler validates | rejected |
| Client sends `t_ns` far in the past | latency measurement is inflated, never negative | clamped |

## 4. Presentation review (the 10-minute judge)

| Judge's question | Where the answer is | Verdict |
|---|---|---|
| What is it, in one sentence? | first line of README | pass |
| Does it actually run? | video 0:00–0:12 shows QNX and the gate; `RESULTS.md` | pass *after* the QNX run |
| What is QNX doing that Linux wouldn't? | priority A/B in the video at 2:05, `measure.sh` rows | pass *after* measurement |
| Is the code real? | 4 core modules, 2 platform files, 1,118 assertions, 7 integration tests | pass |
| Is the safety argument credible? | R1–R5 table, failure-mode table, explicit "not certified" | pass |
| Is it just a simulator? | README limitations + §10 porting path; OS interfaces are real | honest, accepted |
| Is the demo watchable? | `DEMO_SCRIPT.md` has a 2:55 shot list and fallbacks | pass |

## 5. Rule compliance

| Rule | Status |
|---|---|
| Deadline 2026-12-15 14:00 EST = 12/16 04:00 KST | noted everywhere; target submit 12/15 20:00 KST |
| Public repository with OSI licence visible in About | MIT `LICENSE` at repo root; user must create the public repo |
| Video < 3 min, public YouTube, on-device footage | script is 2:55 and opens on the device |
| Build/run instructions with QNX version, target, toolchain | `README.md`, `RUNBOOK.ko.md`, `docs/QNX-EVIDENCE.md` |
| One category | Automotive & Mobility, stated once |
| New project in the submission period | commit history starts December 2026; statement in `SUBMISSION.md` |
| No third-party trademarks or music | script forbids both; no logos in the repo |
| English materials | all submission material is English except `RUNBOOK.ko.md`, which is an internal runbook with an English counterpart (`docs/QNX-EVIDENCE.md`) |

## 6. Accepted risks (documented, not fixed)

1. **Simulated plant.** No real motor, beam or loop. The interfaces are real;
   the physics is a model. Fixing this needs hardware and would not fit the
   submission window.
2. **No sensor heartbeat.** A dead bay sensor looks like "bay free" forever.
   `PG_FAULT_SENSOR` exists as an enum value and is unused. Listed in
   `ARCHITECTURE.md` §6.
3. **No security policy.** Any local client can drive the gate. Fine for a demo,
   not fine for a site; `secpol` is the next step.
4. **QEMU is not a hard real-time platform.** Latency numbers show scheduling
   behaviour, not a certification figure.
5. **`pg_lat_percentile()` sorts on every status call.** 4096 samples is
   microseconds; acceptable, and it keeps the writer lock-free.
6. **Unverified compile surface.** The QNX platform file was written against the
   QNX 8.0 documentation but could not be compiled here. The APIs used are the
   documented ones (`dispatch_create_channel`, `resmgr_attach`, `io_devctl`,
   `SIGEV_PULSE_INIT`, `timer_create`, `MsgReceive`, `MsgSendPulse`), and
   `RUNBOOK.ko.md` §11 lists the errors to expect if a signature differs. This
   is the single largest risk in the submission and the reason the QNX run is
   the user's first task, not the last.

## 7. What the reviewer changed in the repository

- `src/core/pg_gate.c`: exact travel time, latched faults, jam detection,
  obstruction handling at a closed gate.
- `src/core/pg_app.c`: published watchdog state, cycle-latency sampling,
  transition log, priority-inheritance mutex.
- `src/core/pg_lat.c`: percentile and deadline accounting.
- `src/platform/pg_platform_qnx.c`: resource-manager priority, channel-based
  shutdown, supervisor pulse timer.
- `src/tools/parkctl.c`: `bench`, argument parsing, status rendering.
- `tests/test_core.c`: 1,118 assertions; `tests/test_integration.py`: 6 tests.
- `README.md`, `docs/*`, `RUNBOOK.ko.md`, `SUBMISSION.md`, `DEMO_SCRIPT.md`:
  written after the code, against the actual behaviour.
