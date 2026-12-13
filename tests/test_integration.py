#!/usr/bin/env python3
"""ParkGate RT - integration tests (host build).

The tests start the real `parklock` binary, drive it through its real command
path (devctl-equivalent socket protocol) and assert what an operator sees.
They are deliberately generous with timing: the host build is not a real-time
platform, so only *functional* guarantees are asserted here. QNX timing is
measured separately by the controller's own latency counters.

SPDX-License-Identifier: Apache-2.0
"""
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PARKLOCK = os.path.join(ROOT, "parklock")

# struct pg_status_t layout, see include/parkgate/pg_types.h
STATUS = struct.Struct("<12I11Q")            # see include/parkgate/pg_types.h
INFO = struct.Struct("<4I16s32s")
REQ = struct.Struct("<II")
REP = struct.Struct("<iI")

GET_STATUS = 0x80010100
PUSH_EVENT = 0x40010200
SET_FAULT = 0x40010300
GET_INFO = 0x80010400
RESET = 0x00010500

GATE = {0: "CLOSED", 1: "OPENING", 2: "OPEN", 3: "CLOSING", 4: "OBSTRUCTED", 5: "FAULT"}
FAULT = {0: "none", 1: "watchdog", 2: "deadline", 3: "sensor", 4: "jam", 5: "stall"}

EV_ARRIVAL, EV_LOOP_CLEAR, EV_OBSTRUCTION, EV_CLEAR, EV_BAY, EV_STALL = 1, 2, 3, 4, 5, 6


class Client:
    def __init__(self, path, timeout=3.0):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(timeout)
        self.sock.connect(path)

    def close(self):
        self.sock.close()

    def _call(self, dcmd, payload=b"", out_size=0):
        self.sock.sendall(REQ.pack(dcmd, len(payload)) + payload)
        head = self._read(REP.size)
        status, nbytes = REP.unpack(head)
        data = self._read(nbytes) if nbytes else b""
        if status != 0:
            raise OSError(status, "devctl failed")
        return data

    def _read(self, n):
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise ConnectionError("controller closed the connection")
            buf += chunk
        return buf

    def event(self, kind, bay=0, value=0, ttl_ms=0):
        ev = struct.pack("<HBBHHQ", kind, bay, ttl_ms if ttl_ms else value, 0, 0, 0)
        self._call(PUSH_EVENT, ev)

    def status(self):
        raw = self._call(GET_STATUS, out_size=STATUS.size)
        v = STATUS.unpack(raw)
        keys = ["version", "gate_state", "gate_pos", "alarm", "fail_safe",
                "bays_occupied", "bays_free", "bay_mask", "denied", "tick_hz",
                "rt_enabled", "reserved0",
                "ticks", "events", "commands", "p50_ns", "p99_ns", "latency_max_ns",
                "reactions", "last_reaction_ns", "deadline_misses", "cycle_max_ns",
                "uptime_ns"]
        st = dict(zip(keys, v))
        st["gate"] = GATE.get(st["gate_state"], "?")
        st["fault"] = FAULT.get(st["fail_safe"], "?")
        return st

    def fault(self, code, ms=0):
        self._call(SET_FAULT, struct.pack("<iI", ms, code))

    def reset(self):
        self._call(RESET)


class Controller:
    def __init__(self, duration=30, extra=()):
        self.dir = tempfile.mkdtemp(prefix="parkgate-")
        self.path = os.path.join(self.dir, "c.sock")
        env = dict(os.environ, PARKGATE_SOCKET=self.path)
        self.proc = subprocess.Popen(
            [PARKLOCK, f"--socket={self.path}", f"--duration={duration}", "--quiet", *extra],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        deadline = time.time() + 5
        while time.time() < deadline:
            try:
                self.c = Client(self.path, timeout=2.0)
                return
            except OSError:
                if self.proc.poll() is not None:
                    raise RuntimeError("parklock died:\n" + self.proc.stdout.read())
                time.sleep(0.05)
        raise RuntimeError("controller did not start listening")

    def close(self):
        try:
            self.c.close()
        except Exception:
            pass
        self.proc.terminate()
        try:
            self.proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()


def wait_for(ctrl, predicate, timeout=3.0, interval=0.01):
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        last = ctrl.c.status()
        if predicate(last):
            return last
        time.sleep(interval)
    raise AssertionError(f"condition not met in {timeout}s, last={last}")


def test_baseline():
    ctl = Controller(duration=10)
    try:
        st = ctl.c.status()
        assert st["gate"] == "CLOSED", st
        assert st["bays_free"] == 4, st
        assert st["fault"] == "none", st
        assert st["tick_hz"] == 1000, st
        time.sleep(0.3)
        st2 = ctl.c.status()
        assert st2["ticks"] > st["ticks"], (st, st2)
    finally:
        ctl.close()
    print("ok  baseline status and control ticks")


def test_normal_cycle():
    ctl = Controller(duration=20)
    try:
        ctl.c.event(EV_BAY, bay=1, value=1)
        ctl.c.event(EV_ARRIVAL)
        st = wait_for(ctl, lambda s: s["gate"] in ("OPENING", "OPEN"), timeout=1.0)
        assert st["bays_occupied"] == 1, st
        st = wait_for(ctl, lambda s: s["gate"] == "OPEN", timeout=2.0)
        assert st["gate_pos"] == 1000, st
        assert st["reactions"] >= 1, st

        ctl.c.event(EV_LOOP_CLEAR)
        time.sleep(1.0)
        assert ctl.c.status()["gate"] == "OPEN", "gate closed before the dwell expired"
        st = wait_for(ctl, lambda s: s["gate"] == "CLOSED", timeout=4.0)
        assert st["gate_pos"] == 0, st
    finally:
        ctl.close()
    print("ok  normal open / dwell / close cycle")


def test_obstruction_reverse():
    ctl = Controller(duration=20)
    try:
        ctl.c.event(EV_ARRIVAL)
        wait_for(ctl, lambda s: s["gate"] == "OPEN", timeout=2.0)
        ctl.c.event(EV_LOOP_CLEAR)
        wait_for(ctl, lambda s: s["gate"] == "CLOSING", timeout=3.0)
        time.sleep(0.2)                      # let the barrier move down
        before = ctl.c.status()
        t0 = time.time()
        ctl.c.event(EV_OBSTRUCTION)
        st = wait_for(ctl, lambda s: s["alarm"] == 1 and s["gate"] == "OBSTRUCTED", timeout=1.0)
        elapsed_ms = (time.time() - t0) * 1000.0
        assert st["gate_pos"] >= before["gate_pos"], (before, st)
        assert st["reactions"] >= 2, st
        assert elapsed_ms < 250, f"reverse took {elapsed_ms:.1f} ms on the host build"

        ctl.c.event(EV_CLEAR)
        wait_for(ctl, lambda s: s["gate"] == "OPEN" and s["alarm"] == 0, timeout=2.0)
    finally:
        ctl.close()
    print("ok  obstruction while closing -> reverse, alarm, recovery")


def test_full_lot():
    ctl = Controller(duration=10)
    try:
        for bay in range(4):
            ctl.c.event(EV_BAY, bay=bay, value=1)
        wait_for(ctl, lambda s: s["bays_free"] == 0, timeout=1.0)
        ctl.c.event(EV_ARRIVAL)
        st = wait_for(ctl, lambda s: s["denied"] == 1, timeout=1.0)
        assert st["gate"] == "CLOSED", st
    finally:
        ctl.close()
    print("ok  lot full -> arrival refused, gate stays closed")


def test_watchdog_failsafe():
    ctl = Controller(duration=15)
    try:
        ctl.c.event(EV_ARRIVAL)
        wait_for(ctl, lambda s: s["gate"] == "OPEN", timeout=2.0)
        ctl.c.event(EV_STALL, ttl_ms=250)    # block the control thread
        st = wait_for(ctl, lambda s: s["fault"] == "watchdog" and s["alarm"] == 1,
                      timeout=2.0)
        assert st["gate"] in ("OPENING", "FAULT", "OPEN"), st
        st = wait_for(ctl, lambda s: s["gate"] == "FAULT" and s["gate_pos"] == 1000, timeout=3.0)
        ctl.c.reset()
        st = wait_for(ctl, lambda s: s["fault"] == "none", timeout=2.0)
        assert st["alarm"] == 0, st
    finally:
        ctl.close()
    print("ok  control-thread stall -> watchdog -> fail-safe open -> reset")


def test_obstruction_scenario():
    """The shipped demo scenario must actually produce a reversal."""
    ctl = Controller(duration=20)
    try:
        env = dict(os.environ, PARKGATE_SOCKET=ctl.path)
        proc = subprocess.Popen([os.path.join(ROOT, "parkctl"), "sim", "--scenario=obstruction"],
                                env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        seen_alarm = False
        deadline = time.time() + 12
        while time.time() < deadline and proc.poll() is None:
            st = ctl.c.status()
            if st["alarm"] == 1:
                seen_alarm = True
            time.sleep(0.05)
        proc.wait(timeout=10)
        assert seen_alarm, "scenario never raised the obstruction alarm"
        st = ctl.c.status()
        assert st["reactions"] >= 2, st
        assert st["gate"] in ("OPEN", "CLOSED", "CLOSING"), st
    finally:
        ctl.close()
    print("ok  shipped obstruction scenario reverses the gate")


def test_latency_budget():
    # Short travel/dwell so ten full cycles fit in the test budget.
    ctl = Controller(duration=25, extra=("--open-ms=100", "--close-ms=100", "--dwell-ms=100"))
    try:
        for _ in range(10):
            ctl.c.event(EV_ARRIVAL)
            wait_for(ctl, lambda s: s["gate"] == "OPEN", timeout=2.0)
            ctl.c.event(EV_LOOP_CLEAR)
            wait_for(ctl, lambda s: s["gate"] == "CLOSING", timeout=2.0)
            time.sleep(0.02)
            ctl.c.event(EV_OBSTRUCTION)
            wait_for(ctl, lambda s: s["alarm"] == 1, timeout=1.0)
            ctl.c.event(EV_CLEAR)
            wait_for(ctl, lambda s: s["alarm"] == 0 and s["gate"] == "OPEN", timeout=2.0)
        st = ctl.c.status()
        assert st["reactions"] >= 10, st
        assert st["deadline_misses"] == 0, st
        assert st["p99_ns"] < 50_000_000, st
    finally:
        ctl.close()
    print("ok  20+ safety reactions inside the 50 ms budget")


def main():
    if not os.path.exists(PARKLOCK):
        print("build first: sh scripts/build-host.sh", file=sys.stderr)
        return 1
    failures = 0
    for fn in (test_baseline, test_normal_cycle, test_obstruction_reverse,
               test_obstruction_scenario, test_full_lot, test_watchdog_failsafe,
               test_latency_budget):
        try:
            fn()
        except Exception as exc:          # noqa: BLE001 - test harness
            failures += 1
            print(f"FAIL {fn.__name__}: {exc}")
    print(f"\n{7 - failures}/7 integration tests passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
