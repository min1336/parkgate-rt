/*
 * ParkGate RT - shared types.
 *
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 Kim Minhyeok
 */
#ifndef PG_TYPES_H
#define PG_TYPES_H

#include <stdint.h>
#include <stddef.h>

#define PG_NUM_BAYS        4
#define PG_RING_CAPACITY   1024
#define PG_LAT_CAPACITY    4096

#define PG_VERSION_STRING  "1.0.0"

/* Every timestamp in the system is CLOCK_MONOTONIC nanoseconds. On QNX the
 * monotonic clock is system-wide, so a timestamp taken by the sensor process
 * can be compared with a timestamp taken by the controller process. */

typedef enum {
    PG_EV_NONE          = 0,
    PG_EV_ARRIVAL       = 1,  /* authorized vehicle arrived at the gate   */
    PG_EV_LOOP_CLEAR    = 2,  /* vehicle left the safety loop behind gate  */
    PG_EV_OBSTRUCTION   = 3,  /* safety beam blocked                       */
    PG_EV_CLEAR         = 4,  /* safety beam clear                         */
    PG_EV_BAY           = 5,  /* bay occupancy changed (bay, value)        */
    PG_EV_STALL         = 6,  /* test hook: block the control thread       */
    PG_EV_UNSTALL       = 7   /* test hook: release the control thread     */
} pg_event_kind_t;

typedef struct {
    uint16_t kind;      /* pg_event_kind_t                                 */
    uint8_t  bay;       /* 0..PG_NUM_BAYS-1, for PG_EV_BAY                 */
    uint8_t  value;     /* 1 = occupied, 0 = free, for PG_EV_BAY           */
    uint16_t seq;       /* driver sequence number, wraps                   */
    uint16_t reserved;
    uint64_t t_ns;      /* detection time; 0 = stamp on receipt            */
} pg_event_t;

typedef enum {
    PG_GATE_CLOSED      = 0,
    PG_GATE_OPENING     = 1,
    PG_GATE_OPEN        = 2,
    PG_GATE_CLOSING     = 3,
    PG_GATE_OBSTRUCTED  = 4,  /* reversing or held open by the beam         */
    PG_GATE_FAULT       = 5   /* fail-safe: gate driven open, alarm raised  */
} pg_gate_state_t;

typedef enum {
    PG_FAULT_NONE       = 0,
    PG_FAULT_WATCHDOG   = 1,  /* control loop stopped advancing             */
    PG_FAULT_DEADLINE   = 2,  /* reserved for deadline-triggered fail-safe  */
    PG_FAULT_SENSOR     = 3,  /* reserved for sensor heartbeat loss         */
    PG_FAULT_JAM        = 4,  /* gate stopped moving while closing          */
    PG_FAULT_STALL      = 5   /* operator/self-test triggered               */
} pg_fault_t;

typedef enum {
    PG_CMD_NONE         = 0,
    PG_CMD_OPEN         = 1,
    PG_CMD_CLOSE        = 2,
    PG_CMD_REVERSE      = 3,  /* beam hit while closing: drive open now     */
    PG_CMD_HOLD         = 4,
    PG_CMD_FAILSAFE     = 5
} pg_gate_cmd_t;

/* Snapshot returned to clients. Fixed width, no pointers. */
typedef struct {
    uint32_t version;
    uint32_t gate_state;      /* pg_gate_state_t                            */
    int32_t  gate_pos;        /* 0 = closed .. 1000 = fully open            */
    uint32_t alarm;           /* 1 when the alarm is active                 */
    uint32_t fail_safe;       /* pg_fault_t                                 */
    uint32_t bays_occupied;
    uint32_t bays_free;
    uint32_t bay_mask;        /* bit n set = bay n occupied                 */
    uint32_t denied;          /* arrivals refused because the lot is full   */
    uint32_t tick_hz;
    uint32_t rt_enabled;
    uint32_t reserved0;       /* explicit padding: keeps the wire layout
                               * identical on 32- and 64-bit targets      */
    uint64_t ticks;
    uint64_t events;
    uint64_t commands;
    uint64_t p50_ns;
    uint64_t p99_ns;
    uint64_t latency_max_ns;
    uint64_t reactions;       /* measured safety reactions                  */
    uint64_t last_reaction_ns;
    uint64_t deadline_misses;
    uint64_t cycle_max_ns;
    uint64_t uptime_ns;
} pg_status_t;

typedef struct {
    uint32_t version;
    uint32_t tick_hz;
    uint32_t num_bays;
    uint32_t rt_enabled;
    char     platform[16];    /* "qnx" or "host"                            */
    char     build[32];
} pg_info_t;

typedef struct {
    int32_t  dt_ms;           /* how long the control thread should stall    */
    uint32_t fault;           /* pg_fault_t to raise (0 = clear)             */
} pg_fault_cmd_t;

#endif /* PG_TYPES_H */
