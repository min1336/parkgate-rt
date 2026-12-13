# Three-minute demo script

Rules: under 3:00, public on YouTube, footage of the project running on the
device it was built for, no third-party trademarks or music. Judges are not
required to watch past 3:00, so the safety demo must be over before 2:30.

**Subtitles:** `demo/ParkGate_RT_demo.en.srt` carries this narration as English
captions, timed to the shots below. A silent recording with the captions burned
in is acceptable and is the easiest option if narrating in English is awkward:

```bash
ffmpeg -i screen.mp4 -vf "subtitles=demo/ParkGate_RT_demo.en.srt:force_style='FontSize=22,Outline=1'" \
       -c:a copy demo/ParkGate_RT_demo.mp4
```

Spoken narration is nicer if you are comfortable with it; the caption file then
only serves viewers with the sound off.

Total: **2:55**. Narration is English (required). Korean notes are for the
person recording, not for the video.

## Before recording (10 minutes of setup)

1. Boot the QNX QEMU image; confirm `ssh root@<ip>` and `ls -l /dev/parkctl`.
2. Two terminal panes on one screen:
   - **left (wide):** `/data/parkctl watch --interval=150`
   - **right:** commands, font ≥ 18 pt, window about 100×30
3. Zoom the terminal to ~130% so latency numbers are readable at 1080p.
4. Start `parklock` with the default travel times (the shipped scenarios are
   timed for them):
   `/data/parklock --duration=600 --quiet &`
5. Close everything that shows personal information (email, hostname, IP is fine).
6. Do one full rehearsal; note the p50/p99 values you actually see and say those,
   not numbers from this script.

---

## 0:00 – 0:12 · Hook (on-device shot first)

**Screen:** QNX console, `uname -a` visible, gate at CLOSED in `parkctl watch`.

**Action:** type `uname -a`, press Enter.

**Narration:**
> "This is QNX 8.0 on QEMU. It's controlling a parking barrier. The rule I care
> about is one line: when someone walks into a closing gate, it has to reverse —
> not eventually, now."

**Korean note:** 첫 10초에 QNX 화면과 게이트 상태가 반드시 보여야 합니다.

## 0:12 – 0:45 · Normal cycle

**Action:** in the right pane:
`/data/parkctl sim --scenario=arrival`

**Screen:** gate goes CLOSING 0% → OPENING → OPEN 100%, bays show [1]OCC, then
after the dwell the gate closes again. `react p50/p99` updates.

**Narration:**
> "A car arrives. The controller opens, waits for the vehicle to clear the loop,
> dwells one and a half seconds, then closes. Every reaction is timed from the
> sensor edge to the tick that changed the motor command — p50 here is under a
> millisecond."

## 0:45 – 1:30 · The safety case: beam blocked while closing

**Action:**
`/data/parkctl sim --scenario=obstruction`

**Screen:** gate closing, then `OBSTRUCTED`, alarm ON, position climbs back to
100%, then recovers. Point the cursor at the `react` line.

**Narration:**
> "Now a pedestrian crosses while the barrier is closing. The beam event goes
> through the resource manager, the control thread sees it on its next tick and
> commands reverse. Measured reaction: under a millisecond, against a fifty
> millisecond budget. That number is a counter, not a claim — a single sample
> above the budget increments `deadline misses`, and it stays at zero."

**Korean note:** 여기서 `reactions`와 `deadline misses 0`을 손가락으로 짚어 주세요.

## 1:30 – 2:05 · What happens when the controller dies

**Action:**
`/data/parkctl event stall:250`
then
`/data/parkctl status`

**Screen:** `FAULT`, gate 100%, `alarm ON`, `fail-safe: watchdog`.

**Narration:**
> "I just blocked the control thread for two hundred and fifty milliseconds.
> The supervisor runs above it, on a kernel timer pulse. Three missed periods
> and it takes over: the gate is driven open, the alarm latches, and the
> controller will not resume by itself. Only an operator reset brings it back."

**Action:** `/data/parkctl fault none`

## 2:05 – 2:40 · Why it has to be an RTOS

**Screen:** cut to a prepared table (put it in a text file and `cat` it, or show
`RESULTS.md`).

**Narration:**
> "Same binary, same workload, same sensor script. The only change is the
> control thread's priority. At priority 62, a competing CPU hog cannot delay
> the interlock — p99 stays in the same range. At priority 1, the same code
> misses the deadline. The watchdog catches it, which is correct behaviour and
> still the wrong outcome for a gate."

**Action:** `pidin | grep parklock`, then `pidin -p <PID>` — highlight control 62, supervisor 65.

**Korean note:** 표의 숫자는 실제 측정값으로. `RESULTS.md`를 그대로 띄우면 됩니다.

## 2:40 – 2:55 · Close

**Screen:** repository page or README title.

**Narration:**
> "ParkGate RT: a resource manager, a real-time control loop and a watchdog that
> assumes the loop will fail. The code, the QNX evidence map and a forty-five
> minute codelab are in the repository. Thanks."

---

## Fallbacks

| Problem while recording | What to do |
|---|---|
| Latency numbers look bad because the host is loaded | Close other VMs; record again; say the measured number, never a made-up one |
| `sim` runs too slowly for the shot | restart `parklock` with `--open-ms=200 --close-ms=200 --dwell-ms=300` |
| QEMU console too small | `--graphics=no` is fine; use ssh from a terminal with a larger font |
| Watchdog does not trip on `stall:250` | check `parkctl status` shows ticks advancing before the stall; increase to `stall:400` |
| Camera/screen capture not allowed | record the terminal window only; the QNX prompt and `/dev/parkctl` are the evidence |

## Words to avoid

- "certified", "ASIL", "production-ready"
- "99% accuracy", "zero latency", "guaranteed" (say "bounded by the declared
  budget, and measured")
- any company or customer name that is not yours
