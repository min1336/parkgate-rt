/*
 * ParkGate RT - application core: event intake, control tick, watchdog.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>
#include <sched.h>
#include "parkgate/pg_app.h"
#include "parkgate/pg_platform.h"

void pg_app_cfg_default(pg_app_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->tick_hz = 1000;
    cfg->duration_s = 0;
    cfg->rt = 1;
    cfg->stress_threads = 0;
    cfg->quiet = 0;
    cfg->reaction_deadline_ns = 50ull * 1000000ull;
    pg_gate_cfg_default(&cfg->gate);
}

void pg_app_init(pg_app_t *a, const pg_app_cfg_t *cfg, uint64_t now_ns)
{
    pthread_mutexattr_t mattr;

    memset(a, 0, sizeof(*a));
    a->cfg = *cfg;
    a->gcfg = cfg->gate;
    pg_ring_init(&a->ring);
    pg_bay_init(&a->bays);
    pg_gate_init(&a->gate, &a->gcfg, now_ns);
    pg_lat_init(&a->reaction_lat);
    pg_lat_init(&a->cycle_lat);
    pg_deadline_init(&a->reaction_dl, cfg->reaction_deadline_ns);
    a->start_ns = now_ns;
    atomic_store(&a->open_request, 0);
    atomic_store(&a->loop_clear, 1);
    atomic_store(&a->obstruction, 0);
    atomic_store(&a->fail_safe, PG_FAULT_NONE);
    atomic_store(&a->ticks, 0);
    atomic_store(&a->stop, 0);
    a->last_cmd = PG_CMD_NONE;

    /* Priority inheritance keeps the control thread from being blocked by
     * the resource-manager thread when it takes the status lock. */
    pthread_mutexattr_init(&mattr);
    pthread_mutexattr_setprotocol(&mattr, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&a->lock, &mattr);
    pthread_mutexattr_destroy(&mattr);
}

void pg_app_push(pg_app_t *a, const pg_event_t *ev, uint64_t rx_ns)
{
    pg_event_t copy = *ev;

    if (copy.t_ns == 0)
        copy.t_ns = rx_ns;
    pg_ring_push(&a->ring, &copy);
}

void pg_app_set_fault(pg_app_t *a, uint32_t fault)
{
    atomic_store(&a->fail_safe, fault);
}

void pg_app_reset_fault(pg_app_t *a)
{
    uint64_t now = pg_now_ns();

    atomic_store(&a->fail_safe, PG_FAULT_NONE);
    pthread_mutex_lock(&a->lock);
    pg_gate_clear_fault(&a->gate, now);
    pthread_mutex_unlock(&a->lock);
}

static void handle_event(pg_app_t *a, const pg_event_t *ev, uint64_t now)
{
    a->events++;

    switch (ev->kind) {
    case PG_EV_ARRIVAL:
        atomic_store(&a->loop_clear, 0);      /* vehicle is over the loop   */
        a->arrival_ns = ev->t_ns ? ev->t_ns : now;
        if (pg_bay_admit(&a->bays)) {
            atomic_store(&a->open_request, 1);
        } else {
            a->denied++;
        }
        break;
    case PG_EV_LOOP_CLEAR:
        atomic_store(&a->loop_clear, 1);
        atomic_store(&a->open_request, 0);
        a->arrival_ns = 0;              /* the vehicle has been served     */
        break;
    case PG_EV_OBSTRUCTION:
        atomic_store(&a->obstruction, 1);
        a->obstruction_ns = ev->t_ns ? ev->t_ns : now;
        break;
    case PG_EV_CLEAR:
        atomic_store(&a->obstruction, 0);
        a->obstruction_ns = 0;
        break;
    case PG_EV_BAY:
        pg_bay_apply(&a->bays, ev->bay, ev->value);
        break;
    case PG_EV_STALL:
        atomic_store(&a->stall_until_ns,
                     now + (uint64_t)(ev->value ? ev->value : 200) * 1000000ull);
        break;
    case PG_EV_UNSTALL:
        atomic_store(&a->stall_until_ns, 0);
        break;
    default:
        break;
    }
}

void pg_app_tick(pg_app_t *a, uint64_t now_ns, uint64_t expected_ns)
{
    pg_event_t ev;
    pg_gate_inputs_t in;
    pg_gate_cmd_t cmd;
    uint64_t reaction = 0;

    pthread_mutex_lock(&a->lock);

    while (pg_ring_pop(&a->ring, &ev)) {
        uint64_t stamp = ev.t_ns ? ev.t_ns : now_ns;

        handle_event(a, &ev, now_ns);
        if (stamp > now_ns)              /* clock went backwards: ignore    */
            stamp = now_ns;
    }

    in.open_request = atomic_load(&a->open_request);
    in.obstruction  = atomic_load(&a->obstruction);
    in.loop_clear   = atomic_load(&a->loop_clear);
    in.fail_safe    = (int)atomic_load(&a->fail_safe);

    cmd = pg_gate_step(&a->gate, &a->gcfg, &in, now_ns);

    if (cmd != PG_CMD_NONE && cmd != a->last_cmd) {
        a->commands++;
        a->last_cmd = cmd;
        if (!a->cfg.quiet) {
            printf("[%9.3f] gate=%-10s pos=%4d cmd=%-8s alarm=%d bays=%u/%u\n",
                   (double)(now_ns - a->start_ns) / 1e9,
                   pg_gate_state_name(a->gate.state), a->gate.position,
                   pg_gate_cmd_name(cmd), a->gate.alarm,
                   a->bays.occupied_count, (unsigned)PG_NUM_BAYS);
            fflush(stdout);
        }
    }

    /* Measure the safety reaction: event timestamp -> decision tick. Only a
     * command caused by an actual sensor edge produces a sample; a jam or a
     * watchdog trip is internal and must not pollute the latency history. */
    if (cmd == PG_CMD_REVERSE && a->obstruction_ns != 0) {
        reaction = (now_ns > a->obstruction_ns) ? (now_ns - a->obstruction_ns) : 0;
        a->obstruction_ns = 0;
    } else if (cmd == PG_CMD_OPEN && a->arrival_ns != 0) {
        reaction = (now_ns > a->arrival_ns) ? (now_ns - a->arrival_ns) : 0;
        a->arrival_ns = 0;
    }

    /* A pending edge that never produced a command is stale, not a sample. */
    if (a->arrival_ns != 0 && (now_ns - a->arrival_ns) > 1000000000ull)
        a->arrival_ns = 0;
    if (a->obstruction_ns != 0 && (now_ns - a->obstruction_ns) > 1000000000ull)
        a->obstruction_ns = 0;

    if (reaction) {
        pg_lat_add(&a->reaction_lat, reaction);
        pg_deadline_check(&a->reaction_dl, reaction);
        a->reactions++;
        a->last_reaction_ns = reaction;
    }
    if (a->reaction_dl.misses != a->deadline_misses)
        a->deadline_misses = a->reaction_dl.misses;

    a->dropped = pg_ring_dropped(&a->ring);
    {
        uint64_t late = (now_ns > expected_ns) ? (now_ns - expected_ns) : 0;
        pg_lat_add(&a->cycle_lat, late);
        if (late > a->cycle_max_ns)
            a->cycle_max_ns = late;
    }

    pthread_mutex_unlock(&a->lock);
    atomic_fetch_add(&a->ticks, 1);
}

void pg_app_supervise(pg_app_t *a, uint64_t now_ns)
{
    uint64_t ticks = atomic_load(&a->ticks);

    (void)now_ns;
    if (ticks == a->watch_last_ticks) {
        a->watch_stalled++;
    } else {
        a->watch_stalled = 0;
        a->watch_last_ticks = ticks;
    }

    /* Three consecutive idle supervision periods (~60 ms at 20 ms period)
     * without a control tick means the control thread is gone: fail-safe. */
    if (a->watch_stalled >= 3 && atomic_load(&a->fail_safe) == PG_FAULT_NONE)
        atomic_store(&a->fail_safe, (uint32_t)PG_FAULT_WATCHDOG);
}

void pg_app_control_loop(pg_app_t *a)
{
    uint64_t period = 1000000000ull / (uint64_t)(a->cfg.tick_hz > 0 ? a->cfg.tick_hz : 1000);
    uint64_t next = pg_now_ns() + period;

    pg_lock_memory();
    pg_set_priority(PG_PRIO_CONTROL, a->cfg.rt);

    while (!atomic_load(&a->stop)) {
        uint64_t now = pg_now_ns();

        {
            uint64_t stall = atomic_load(&a->stall_until_ns);
            if (stall > now) {
                /* Test hook: behave like a control thread that was preempted
                 * by something it should never have been preempted by. */
                pg_sleep_ns(stall - now);
                atomic_store(&a->stall_until_ns, 0);
                next = pg_now_ns() + period;
                continue;
            }
        }
        if (now < next) {
            pg_sleep_until_ns(next);
            now = pg_now_ns();
        }
        pg_app_tick(a, now, next);
        next += period;
        if (now + period > next + period * 4)     /* fell far behind      */
            next = now + period;
    }
}

void pg_app_supervisor_loop(pg_app_t *a)
{
    const uint64_t period = 20ull * 1000000ull;

    pg_set_priority(PG_PRIO_SUPERVISOR, a->cfg.rt);
    while (!atomic_load(&a->stop)) {
        pg_platform_wait_supervisor(period);
        pg_app_supervise(a, pg_now_ns());
    }
}

void pg_app_stress_loop(pg_app_t *a)
{
    volatile uint64_t x = 1469598103934665603ull;

    pg_set_priority(PG_PRIO_STRESS, 1);
    while (!atomic_load(&a->stop)) {
        int i;
        for (i = 0; i < 200000; i++)
            x = (x ^ (uint64_t)i) * 1099511628211ull;
    }
}

double pg_app_load_average(const pg_app_t *a)
{
    (void)a;
    return 0.0;
}

pg_status_t pg_app_status(pg_app_t *a, uint64_t now_ns)
{
    pg_status_t s;

    memset(&s, 0, sizeof(s));
    pthread_mutex_lock(&a->lock);
    s.version = 1;
    s.gate_state = (uint32_t)a->gate.state;
    s.gate_pos = a->gate.position;
    s.alarm = (uint32_t)(a->gate.alarm ? 1 : 0);
    {
        uint32_t fs = atomic_load(&a->fail_safe);
        s.fail_safe = fs ? fs : (uint32_t)a->gate.fault;
    }
    s.bays_occupied = a->bays.occupied_count;
    s.bays_free = PG_NUM_BAYS - a->bays.occupied_count;
    s.bay_mask = pg_bay_mask(&a->bays);
    s.denied = a->bays.denied;
    s.tick_hz = (uint32_t)a->cfg.tick_hz;
    s.rt_enabled = (uint32_t)(a->cfg.rt ? 1 : 0);
    s.ticks = atomic_load(&a->ticks);
    s.events = a->events;
    s.commands = a->commands;
    s.p50_ns = pg_lat_percentile(&a->reaction_lat, 50);
    s.p99_ns = pg_lat_percentile(&a->reaction_lat, 99);
    s.latency_max_ns = pg_lat_max(&a->reaction_lat);
    s.reactions = a->reactions;
    s.last_reaction_ns = a->last_reaction_ns;
    s.deadline_misses = a->reaction_dl.misses;
    s.cycle_max_ns = pg_lat_max(&a->cycle_lat);
    s.uptime_ns = (now_ns > a->start_ns) ? (now_ns - a->start_ns) : 0;
    pthread_mutex_unlock(&a->lock);
    return s;
}

pg_info_t pg_app_info(pg_app_t *a)
{
    pg_info_t i;

    memset(&i, 0, sizeof(i));
    i.version = 1;
    i.tick_hz = (uint32_t)a->cfg.tick_hz;
    i.num_bays = PG_NUM_BAYS;
    i.rt_enabled = (uint32_t)(a->cfg.rt ? 1 : 0);
    snprintf(i.platform, sizeof(i.platform), "%s", pg_platform_name());
    snprintf(i.build, sizeof(i.build), "%s", PG_VERSION_STRING);
    return i;
}
