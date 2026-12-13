/*
 * ParkGate RT - gate interlock state machine.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>
#include "parkgate/pg_gate.h"

void pg_gate_cfg_default(pg_gate_cfg_t *cfg)
{
    cfg->open_ms          = 600;
    cfg->close_ms         = 800;
    cfg->dwell_ms         = 1500;
    cfg->travel_timeout_ms = 4000;
    cfg->jam_ms           = 400;
}

void pg_gate_init(pg_gate_t *g, const pg_gate_cfg_t *cfg, uint64_t now_ns)
{
    (void)cfg;
    memset(g, 0, sizeof(*g));
    g->state = PG_GATE_CLOSED;
    g->position = PG_POS_CLOSED;
    g->target = PG_POS_CLOSED;
    g->state_since_ns = now_ns;
    g->last_step_ns = now_ns;
    g->move_since_ns = now_ns;
    g->travel_start_ns = now_ns;
}

const char *pg_gate_state_name(pg_gate_state_t s)
{
    switch (s) {
    case PG_GATE_CLOSED:     return "CLOSED";
    case PG_GATE_OPENING:    return "OPENING";
    case PG_GATE_OPEN:       return "OPEN";
    case PG_GATE_CLOSING:    return "CLOSING";
    case PG_GATE_OBSTRUCTED: return "OBSTRUCTED";
    case PG_GATE_FAULT:      return "FAULT";
    }
    return "?";
}

const char *pg_gate_cmd_name(pg_gate_cmd_t c)
{
    switch (c) {
    case PG_CMD_NONE:     return "none";
    case PG_CMD_OPEN:     return "open";
    case PG_CMD_CLOSE:    return "close";
    case PG_CMD_REVERSE:  return "reverse";
    case PG_CMD_HOLD:     return "hold";
    case PG_CMD_FAILSAFE: return "failsafe";
    }
    return "?";
}

static int32_t abs32(int32_t v)
{
    return v < 0 ? -v : v;
}

/* Move the barrier `dt_ns` closer to its target at the configured rate. */
static int gate_move(pg_gate_t *g, const pg_gate_cfg_t *cfg, uint64_t dt_ns)
{
    uint32_t travel_ms = (g->target == PG_POS_OPEN) ? cfg->open_ms : cfg->close_ms;
    int64_t den;
    int64_t num;
    int32_t step;
    int moved = 0;

    if (travel_ms == 0)
        travel_ms = 1;
    den = (int64_t)travel_ms * 1000000;
    num = (int64_t)PG_POS_OPEN * (int64_t)dt_ns + g->move_frac;
    step = (int32_t)(num / den);
    g->move_frac = num % den;
    if (step < 1)
        return 0;                     /* not enough time for one unit yet  */

    if (g->position < g->target) {
        g->position += step;
        if (g->position > g->target)
            g->position = g->target;
        moved = 1;
    } else if (g->position > g->target) {
        g->position -= step;
        if (g->position < g->target)
            g->position = g->target;
        moved = 1;
    }
    if (moved)
        g->move_since_ns = g->last_step_ns;
    return moved;
}

static void set_state(pg_gate_t *g, pg_gate_state_t s, uint64_t now_ns)
{
    if (g->state != s) {
        g->state = s;
        g->state_since_ns = now_ns;
    }
}

void pg_gate_clear_fault(pg_gate_t *g, uint64_t now_ns)
{
    if (g->state == PG_GATE_FAULT) {
        g->fault = PG_FAULT_NONE;
        g->alarm = 0;
        g->target = (g->position < PG_POS_OPEN) ? PG_POS_CLOSED : PG_POS_OPEN;
        set_state(g, PG_GATE_OPEN, now_ns);
    } else {
        g->fault = PG_FAULT_NONE;
        g->alarm = 0;
    }
}

pg_gate_cmd_t pg_gate_step(pg_gate_t *g, const pg_gate_cfg_t *cfg,
                           const pg_gate_inputs_t *in, uint64_t now_ns)
{
    pg_gate_cmd_t cmd = PG_CMD_NONE;
    uint64_t dt_ns;
    int motion;

    dt_ns = (now_ns > g->last_step_ns) ? (now_ns - g->last_step_ns) : 0;
    if (dt_ns > 1000000000ull)         /* first tick after a stall: clamp   */
        dt_ns = 1000000ull;

    /* R2: fail-safe outranks everything. */
    if (in->fail_safe != PG_FAULT_NONE) {
        if (g->fault == PG_FAULT_NONE) {
            g->fault = (uint32_t)in->fail_safe;
            cmd = PG_CMD_FAILSAFE;
        }
        g->alarm = 1;
        g->reverse_latched = 1;
        g->dwelling = 0;
        if (g->target != PG_POS_OPEN) {
            g->target = PG_POS_OPEN;
            g->travel_start_ns = now_ns;
        }
        set_state(g, PG_GATE_FAULT, now_ns);
        g->last_step_ns = now_ns;
        motion = gate_move(g, cfg, dt_ns);
        (void)motion;
        return cmd;
    }

    /* Internal faults (jam, travel timeout) latch here until an operator
     * clears them: an interlock must never resume by itself. The barrier
     * continues to its fail-safe position, but no other rule may run. */
    if (g->state == PG_GATE_FAULT) {
        g->last_step_ns = now_ns;
        (void)gate_move(g, cfg, dt_ns);
        return PG_CMD_NONE;
    }

    /* R1 / R3: a blocked beam must never be overridden by a close request. */
    if (in->obstruction) {
        if (g->position > PG_POS_CLOSED) {
            if (g->target != PG_POS_OPEN) {
                g->target = PG_POS_OPEN;
                g->reverse_latched = 1;
                g->alarm = 1;
                g->travel_start_ns = now_ns;
                cmd = PG_CMD_REVERSE;
            }
            set_state(g, PG_GATE_OBSTRUCTED, now_ns);
        } else {
            /* Beam blocked at a closed gate: keep it closed and hold. */
            g->target = PG_POS_CLOSED;
            set_state(g, PG_GATE_OBSTRUCTED, now_ns);
        }
    } else if (g->reverse_latched && g->position >= PG_POS_OPEN) {
        g->reverse_latched = 0;
        g->alarm = 0;                 /* fully open, obstruction gone      */
    }

    /* Normal open request (blocked beam still wins). */
    if (!in->obstruction && in->open_request && g->position < PG_POS_OPEN) {
        if (g->target != PG_POS_OPEN) {
            g->target = PG_POS_OPEN;
            g->travel_start_ns = now_ns;
            cmd = PG_CMD_OPEN;
        }
        g->dwelling = 0;
        set_state(g, PG_GATE_OPENING, now_ns);
    }

    /* Dwell and close: only when open, clear, and the loop is empty. */
    if (!in->obstruction && !in->open_request && in->loop_clear &&
        g->position >= PG_POS_OPEN && g->target == PG_POS_OPEN) {
        if (!g->dwelling) {
            g->dwelling = 1;
            g->dwell_start_ns = now_ns;
        } else if ((now_ns - g->dwell_start_ns) >= (uint64_t)cfg->dwell_ms * 1000000ull) {
            g->target = PG_POS_CLOSED;
            g->dwelling = 0;
            g->travel_start_ns = now_ns;
            g->move_since_ns = now_ns;
            g->move_ref_pos = g->position;
            cmd = PG_CMD_CLOSE;
        }
    } else if (in->open_request || !in->loop_clear || in->obstruction) {
        g->dwelling = 0;
    }

    /* R4: closing but the barrier stopped moving. */
    if (g->target == PG_POS_CLOSED && g->position > PG_POS_CLOSED &&
        cmd != PG_CMD_REVERSE && (now_ns - g->move_since_ns) >= (uint64_t)cfg->jam_ms * 1000000ull &&
        abs32(g->position - g->move_ref_pos) < 4) {
        g->fault = PG_FAULT_JAM;
        g->alarm = 1;
        g->target = PG_POS_OPEN;
        g->reverse_latched = 1;
        g->travel_start_ns = now_ns;
        cmd = PG_CMD_REVERSE;
        set_state(g, PG_GATE_OBSTRUCTED, now_ns);
    }
    if (g->position != g->move_ref_pos && g->target == PG_POS_CLOSED) {
        g->move_ref_pos = g->position;
        g->move_since_ns = now_ns;
    }

    /* R5: a travel that never finishes is a fault. */
    if ((g->state == PG_GATE_OPENING || g->state == PG_GATE_CLOSING ||
         g->state == PG_GATE_OBSTRUCTED) &&
        (now_ns - g->travel_start_ns) >= (uint64_t)cfg->travel_timeout_ms * 1000000ull &&
        g->position != g->target) {
        g->fault = PG_FAULT_DEADLINE;
        g->alarm = 1;
        g->target = PG_POS_OPEN;
        g->travel_start_ns = now_ns;
        cmd = PG_CMD_FAILSAFE;
        set_state(g, PG_GATE_FAULT, now_ns);
    }

    g->last_step_ns = now_ns;
    motion = gate_move(g, cfg, dt_ns);

    /* Derive the displayed state from position/target when nothing else
     * claims the state. A latched reversal keeps OBSTRUCTED until the gate
     * is fully open; a blocked beam at a closed gate falls back to CLOSED
     * as soon as the beam clears. */
    if (g->state != PG_GATE_FAULT &&
        !(g->state == PG_GATE_OBSTRUCTED && (g->reverse_latched || in->obstruction))) {
        if (g->target == PG_POS_OPEN)
            set_state(g, g->position >= PG_POS_OPEN ? PG_GATE_OPEN : PG_GATE_OPENING, now_ns);
        else
            set_state(g, g->position <= PG_POS_CLOSED ? PG_GATE_CLOSED : PG_GATE_CLOSING, now_ns);
    }
    (void)motion;
    return cmd;
}
