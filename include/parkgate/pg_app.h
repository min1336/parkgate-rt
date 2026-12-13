/*
 * ParkGate RT - application core shared by the QNX and host platforms.
 *
 * Threads:
 *   control     SCHED_FIFO, period = 1/tick_hz, owns the interlock
 *   supervisor  SCHED_FIFO (higher), watchdog + fail-safe
 *   rm          dispatch thread, serves /dev/parkctl
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_APP_H
#define PG_APP_H

#include <pthread.h>
#include <stdatomic.h>
#include "pg_types.h"
#include "pg_ring.h"
#include "pg_bay.h"
#include "pg_gate.h"
#include "pg_lat.h"

#define PG_PRIO_CONTROL     62
#define PG_PRIO_SUPERVISOR  65
#define PG_PRIO_RESMGR      20
#define PG_PRIO_STRESS      55

typedef struct {
    int      tick_hz;
    int      duration_s;         /* 0 = run until signalled                 */
    int      rt;                 /* 1 = SCHED_FIFO for control/supervisor   */
    int      stress_threads;     /* competing CPU load                      */
    int      quiet;              /* 1 = no transition log on stdout         */
    uint64_t reaction_deadline_ns; /* default 50 ms                         */
    pg_gate_cfg_t gate;
} pg_app_cfg_t;

typedef struct {
    pg_ring_t        ring;
    pg_bay_t         bays;
    pg_gate_t        gate;
    pg_gate_cfg_t    gcfg;
    pg_app_cfg_t     cfg;

    pthread_mutex_t  lock;       /* guards gate, bays, latencies, counters  */

    pg_lat_t         reaction_lat;
    pg_deadline_t    reaction_dl;
    pg_lat_t         cycle_lat;

    _Atomic int      open_request;
    _Atomic int      loop_clear;
    _Atomic int      obstruction;
    _Atomic uint32_t fail_safe;
    _Atomic uint64_t ticks;
    _Atomic int      stop;
    _Atomic uint64_t stall_until_ns;

    uint64_t         arrival_ns;
    uint64_t         obstruction_ns;
    uint64_t         start_ns;

    uint64_t         events;
    uint64_t         commands;
    uint64_t         denied;
    uint64_t         reactions;
    uint64_t         last_reaction_ns;
    uint64_t         deadline_misses;
    uint64_t         cycle_max_ns;
    uint64_t         dropped;
    pg_gate_cmd_t    last_cmd;
    uint64_t         watch_last_ticks;
    uint32_t         watch_stalled;
} pg_app_t;

void        pg_app_cfg_default(pg_app_cfg_t *cfg);
void        pg_app_init(pg_app_t *a, const pg_app_cfg_t *cfg, uint64_t now_ns);
void        pg_app_push(pg_app_t *a, const pg_event_t *ev, uint64_t rx_ns);
void        pg_app_set_fault(pg_app_t *a, uint32_t fault);
void        pg_app_reset_fault(pg_app_t *a);
pg_status_t pg_app_status(pg_app_t *a, uint64_t now_ns);
pg_info_t   pg_app_info(pg_app_t *a);
void        pg_app_tick(pg_app_t *a, uint64_t now_ns, uint64_t expected_ns);
void        pg_app_supervise(pg_app_t *a, uint64_t now_ns);
void        pg_app_control_loop(pg_app_t *a);
void        pg_app_supervisor_loop(pg_app_t *a);
void        pg_app_stress_loop(pg_app_t *a);
double      pg_app_load_average(const pg_app_t *a);

#endif /* PG_APP_H */
