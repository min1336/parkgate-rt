#!/usr/bin/env python3
"""Render the ParkGate RT architecture diagram used as the Devpost thumbnail.

    python3 scripts/make_diagram.py   -> docs/parkgate-architecture.png (1500x1000)

SPDX-License-Identifier: Apache-2.0
"""
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import FancyArrowPatch, FancyBboxPatch

BG = "#0f1620"
BOX = "#1b2534"
EDGE = "#3d4b60"
TXT = "#e8eef7"
MUTED = "#93a4bb"
ACCENT = "#4fd1c5"
WARN = "#f6ad55"

fig, ax = plt.subplots(figsize=(15, 10), dpi=100)
fig.patch.set_facecolor(BG)
ax.set_facecolor(BG)
ax.set_xlim(0, 150)
ax.set_ylim(0, 100)
ax.axis("off")


def box(x, y, w, h, title, sub=None, accent=None, title_size=15, sub_size=11):
    p = FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0.6,rounding_size=1.2",
                       linewidth=1.6, edgecolor=accent or EDGE, facecolor=BOX, zorder=2)
    ax.add_patch(p)
    ax.text(x + w / 2, y + h / 2 + (2.2 if sub else 0), title, ha="center", va="center",
            color=TXT, fontsize=title_size, fontweight="bold", zorder=3)
    if sub:
        ax.text(x + w / 2, y + h / 2 - 3.4, sub, ha="center", va="center",
                color=MUTED, fontsize=sub_size, zorder=3)


def arrow(x1, y1, x2, y2, color=MUTED, style="-|>", ls="-"):
    ax.add_patch(FancyArrowPatch((x1, y1), (x2, y2), arrowstyle=style,
                                 mutation_scale=18, linewidth=1.6,
                                 color=color, linestyle=ls, zorder=1,
                                 shrinkA=2, shrinkB=2))


ax.text(75, 95, "ParkGate RT", ha="center", color=TXT, fontsize=30, fontweight="bold")
ax.text(75, 89.5, "a deterministic parking-gate interlock on QNX 8.0 — 1 kHz control loop, 50 ms safety deadline",
        ha="center", color=MUTED, fontsize=13)

# Row 1: clients -> resource manager
box(6, 66, 30, 14, "parkctl / HMI", "separate process")
box(58, 66, 34, 14, "/dev/parkctl", "QNX resource manager\nresmgr_attach · dispatch", accent=ACCENT)
box(112, 66, 32, 14, "sensor edges", "loop · beam · 4 bays\n(devctl messages)")

arrow(36, 73, 57, 73, color=ACCENT)
arrow(111, 73, 93, 73, color=ACCENT)

# Row 2: ring
box(58, 48, 34, 10, "lock-free ring", "SPSC · release/acquire · drops counted")
arrow(75, 65.5, 75, 58.6, color=ACCENT)

# Row 3: control thread
box(50, 26, 50, 15, "control thread  ·  SCHED_FIFO 62", "pg_gate_step() every 1 ms", accent=WARN)
arrow(75, 47.5, 75, 41.6, color=ACCENT)

# supervisor
box(108, 26, 36, 15, "supervisor  ·  prio 65", "watches the control tick counter\n3 missed periods → fail-safe open", accent=WARN)
ax.add_patch(FancyArrowPatch((100.5, 33.5), (107.4, 33.5), arrowstyle="-|>", mutation_scale=18,
                             linewidth=1.6, color=WARN, zorder=1))

# actuator / gate
box(6, 26, 38, 15, "barrier motor + beam", "simulated plant, real devctl interface")
ax.add_patch(FancyArrowPatch((49.4, 33.5), (44.6, 33.5), arrowstyle="-|>", mutation_scale=18,
                             linewidth=1.6, color=WARN, zorder=1))

# Row 4: measurement
box(6, 6, 60, 13, "measurement", "sensor timestamp → decision tick\np50 · p99 · max · deadline misses · jitter")
box(74, 6, 70, 13, "why it is QNX", "same binary, same load, priority 62 vs 1 —\nonly the RTOS keeps the deadline", accent=ACCENT)

arrow(75, 25.4, 55, 19.4, color=MUTED, ls="--")
arrow(96, 25.4, 100, 19.4, color=MUTED, ls="--")

ax.text(6, 1.5, "QNX 8.0 (QNX Everywhere) · QEMU x86_64 · qcc gcc_ntox86_64 · github.com/min1336/parkgate-rt",
        ha="left", color="#6b7c93", fontsize=10)

fig.savefig("docs/parkgate-architecture.png", facecolor=BG, bbox_inches="tight", pad_inches=0.35)
print("wrote docs/parkgate-architecture.png")
