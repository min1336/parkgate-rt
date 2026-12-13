/*
 * ParkGate RT - gate interlock state machine.
 *
 * The interlock is a pure function of (state, inputs, time). It never calls
 * the OS, so every safety rule is exercised by host unit tests and the exact
 * same object code runs on QNX.
 *
 * Safety rules encoded here:
 *   R1  A blocked safety beam while closing reverses the motor immediately;
 *       the reverse command is issued on the same tick the event is consumed.
 *   R2  Fail-safe input (watchdog, jam, operator) drives the gate open and
 *       raises the alarm regardless of every other input.
 *   R3  The gate never closes while the beam is blocked or a vehicle is
 *       still on the loop.
 *   R4  A gate that stops moving while closing is a jam: reverse + alarm.
 *   R5  Opening/closing that exceeds its travel budget is a fault.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_GATE_H
#define PG_GATE_H

#include <stdint.h>
#include "pg_types.h"

#define PG_POS_CLOSED   0
#define PG_POS_OPEN     1000

typedef struct {
    uint32_t open_ms;         /* full travel, closed -> open               */
    uint32_t close_ms;        /* full travel, open -> closed               */
    uint32_t dwell_ms;        /* hold open after the loop clears           */
    uint32_t travel_timeout_ms; /* R5 budget for one full travel           */
    uint32_t jam_ms;          /* R4: no movement while closing = jam       */
} pg_gate_cfg_t;

typedef struct {
    pg_gate_state_t state;
    int32_t  position;        /* 0..1000                                   */
    int32_t  target;          /* 0 or 1000                                 */
    int      alarm;
    int      reverse_latched; /* set until the gate is fully open again     */
    int      dwelling;
    uint64_t dwell_start_ns;
    uint64_t state_since_ns;
    uint64_t move_since_ns;   /* last time the gate actually moved         */
    uint64_t travel_start_ns; /* start of the current travel               */
    uint64_t last_step_ns;    /* previous pg_gate_step() call              */
    int32_t  move_ref_pos;
    int64_t  move_frac;       /* sub-step remainder for exact travel time   */
    uint32_t fault;           /* pg_fault_t                                */
} pg_gate_t;

typedef struct {
    int open_request;         /* an admitted vehicle is waiting            */
    int obstruction;          /* safety beam blocked                       */
    int loop_clear;           /* vehicle has left the loop                 */
    int fail_safe;            /* pg_fault_t, 0 = healthy                   */
} pg_gate_inputs_t;

void         pg_gate_cfg_default(pg_gate_cfg_t *cfg);
void         pg_gate_init(pg_gate_t *g, const pg_gate_cfg_t *cfg, uint64_t now_ns);
pg_gate_cmd_t pg_gate_step(pg_gate_t *g, const pg_gate_cfg_t *cfg,
                           const pg_gate_inputs_t *in, uint64_t now_ns);
void         pg_gate_clear_fault(pg_gate_t *g, uint64_t now_ns);
const char  *pg_gate_state_name(pg_gate_state_t s);
const char  *pg_gate_cmd_name(pg_gate_cmd_t c);

#endif /* PG_GATE_H */
