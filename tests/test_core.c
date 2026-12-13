/*
 * ParkGate RT - unit tests for the platform-independent core.
 *
 * No test framework: one binary, one exit code. Run with `make check` (QNX)
 * or `./test_core` after the host build.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parkgate/pg_types.h"
#include "parkgate/pg_ring.h"
#include "parkgate/pg_bay.h"
#include "parkgate/pg_lat.h"
#include "parkgate/pg_gate.h"
#include "parkgate/pg_app.h"
#include "parkgate/pg_platform.h"

static unsigned g_checks;
static unsigned g_failures;

#define CHECK(cond) do {                                                     \
    g_checks++;                                                             \
    if (!(cond)) {                                                          \
        g_failures++;                                                       \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
    }                                                                       \
} while (0)

#define CHECK_EQ(a, b) do {                                                  \
    long long _a = (long long)(a), _b = (long long)(b);                     \
    g_checks++;                                                             \
    if (_a != _b) {                                                         \
        g_failures++;                                                       \
        printf("FAIL %s:%d: %s (%lld) != %s (%lld)\n",                      \
               __FILE__, __LINE__, #a, _a, #b, _b);                         \
    }                                                                       \
} while (0)

/* ---- platform stubs: the core must not need an OS to be tested ---------- */
uint64_t pg_now_ns(void) { return 0; }
void pg_sleep_until_ns(uint64_t d) { (void)d; }
void pg_sleep_ns(uint64_t n) { (void)n; }
int  pg_set_priority(int p, int f) { (void)p; (void)f; return 0; }
void pg_lock_memory(void) { }
const char *pg_platform_name(void) { return "test"; }
int  pg_platform_serve(pg_app_t *a) { (void)a; return 0; }
void pg_platform_wait_supervisor(uint64_t p) { (void)p; }

static pg_event_t ev(pg_event_kind_t kind, unsigned bay, unsigned value, uint64_t t_ns)
{
    pg_event_t e;
    memset(&e, 0, sizeof(e));
    e.kind = (uint16_t)kind;
    e.bay = (uint8_t)bay;
    e.value = (uint8_t)value;
    e.t_ns = t_ns;
    return e;
}

static void test_ring(void)
{
    pg_ring_t r;
    pg_event_t in, out;
    unsigned i;

    pg_ring_init(&r);
    CHECK_EQ(pg_ring_depth(&r), 0);
    CHECK(pg_ring_pop(&r, &out) == 0);

    for (i = 0; i < 1500; i++) {
        in = ev(PG_EV_BAY, 0, (i & 1), i);
        pg_ring_push(&r, &in);
    }
    CHECK_EQ(pg_ring_dropped(&r), 476);   /* 1500 pushed, 1024 buffered     */
    CHECK_EQ(pg_ring_depth(&r), PG_RING_CAPACITY);
    CHECK(pg_ring_pop(&r, &out) == 1);
    CHECK_EQ(out.t_ns, 0);                /* ring keeps the oldest events   */

    pg_ring_init(&r);
    for (i = 0; i < PG_RING_CAPACITY; i++) {
        in = ev(PG_EV_ARRIVAL, 0, 0, i);
        CHECK(pg_ring_push(&r, &in) == 1);
    }
    in = ev(PG_EV_ARRIVAL, 0, 0, 9999);
    CHECK(pg_ring_push(&r, &in) == 0);
    CHECK_EQ(pg_ring_dropped(&r), 1);
    CHECK(pg_ring_pop(&r, &out) == 1);
    CHECK_EQ(out.t_ns, 0);
    CHECK_EQ(pg_ring_depth(&r), PG_RING_CAPACITY - 1);
}

static void test_bay(void)
{
    pg_bay_t b;

    pg_bay_init(&b);
    CHECK_EQ(b.occupied_count, 0);
    CHECK(pg_bay_has_free(&b));
    CHECK(pg_bay_admit(&b) == 1);

    CHECK(pg_bay_apply(&b, 0, 1) == 1);
    CHECK_EQ(b.occupied_count, 1);
    CHECK(pg_bay_apply(&b, 0, 1) == 0);      /* no edge, no change        */
    CHECK_EQ(pg_bay_mask(&b), 1u);
    CHECK(pg_bay_apply(&b, 3, 1) == 1);
    CHECK_EQ(pg_bay_mask(&b), 0x9u);
    CHECK(pg_bay_apply(&b, 3, 0) == 1);
    CHECK_EQ(b.occupied_count, 1);

    CHECK(pg_bay_apply(&b, 1, 1) == 1);
    CHECK(pg_bay_apply(&b, 2, 1) == 1);
    CHECK(pg_bay_apply(&b, 3, 1) == 1);
    CHECK_EQ(b.occupied_count, 4);
    CHECK(pg_bay_admit(&b) == 0);
    CHECK_EQ(b.denied, 1);
    CHECK(pg_bay_apply(&b, 9, 1) == 0);      /* out of range ignored      */
}

static void test_latency(void)
{
    pg_lat_t l;
    pg_deadline_t d;
    unsigned i;

    pg_lat_init(&l);
    CHECK_EQ(pg_lat_percentile(&l, 50), 0);
    for (i = 1; i <= 100; i++)
        pg_lat_add(&l, (uint64_t)i * 1000);
    CHECK_EQ(pg_lat_max(&l), 100000);
    CHECK_EQ(pg_lat_percentile(&l, 50), 50000);
    CHECK_EQ(pg_lat_percentile(&l, 99), 99000);
    CHECK_EQ(pg_lat_percentile(&l, 100), 100000);
    CHECK_EQ(pg_lat_percentile(&l, 0), 1000);

    pg_deadline_init(&d, 50000);
    CHECK(pg_deadline_check(&d, 49000) == 1);
    CHECK(pg_deadline_check(&d, 50000) == 1);
    CHECK(pg_deadline_check(&d, 50001) == 0);
    CHECK_EQ(d.misses, 1);
    CHECK_EQ(d.checked, 3);
}

static void run_ticks(pg_gate_t *g, const pg_gate_cfg_t *cfg,
                      const pg_gate_inputs_t *in, uint64_t *now, unsigned ms,
                      pg_gate_cmd_t *last_cmd)
{
    unsigned i;

    for (i = 0; i < ms; i++) {
        *now += 1000000ull;
        *last_cmd = pg_gate_step(g, cfg, in, *now);
    }
}

static void test_gate_cycle(void)
{
    pg_gate_cfg_t cfg;
    pg_gate_t g;
    pg_gate_inputs_t in;
    uint64_t now = 0;
    pg_gate_cmd_t cmd = PG_CMD_NONE;
    unsigned ms;

    pg_gate_cfg_default(&cfg);
    cfg.open_ms = 600;
    cfg.close_ms = 800;
    cfg.dwell_ms = 1500;
    pg_gate_init(&g, &cfg, now);

    memset(&in, 0, sizeof(in));
    in.loop_clear = 1;

    in.open_request = 1;
    cmd = pg_gate_step(&g, &cfg, &in, now);
    CHECK_EQ(cmd, PG_CMD_OPEN);
    CHECK_EQ(g.state, PG_GATE_OPENING);

    for (ms = 0; ms < 700 && g.position < PG_POS_OPEN; ms++) {
        now += 1000000ull;
        pg_gate_step(&g, &cfg, &in, now);
    }
    CHECK_EQ(g.position, PG_POS_OPEN);
    CHECK_EQ(g.state, PG_GATE_OPEN);
    CHECK(ms >= 580 && ms <= 640);          /* ~600 ms travel             */

    /* Vehicle clears the loop: dwell, then close. */
    in.open_request = 0;
    for (ms = 0; ms < 1500; ms++) {
        now += 1000000ull;
        cmd = pg_gate_step(&g, &cfg, &in, now);
    }
    CHECK(cmd != PG_CMD_CLOSE);             /* not yet                    */
    for (ms = 0; ms < 20 && cmd != PG_CMD_CLOSE; ms++) {
        now += 1000000ull;
        cmd = pg_gate_step(&g, &cfg, &in, now);
    }
    CHECK_EQ(cmd, PG_CMD_CLOSE);
    CHECK_EQ(g.state, PG_GATE_CLOSING);

    for (ms = 0; ms < 900 && g.position > PG_POS_CLOSED; ms++) {
        now += 1000000ull;
        pg_gate_step(&g, &cfg, &in, now);
    }
    CHECK_EQ(g.position, PG_POS_CLOSED);
    CHECK_EQ(g.state, PG_GATE_CLOSED);
}

static void test_gate_obstruction(void)
{
    pg_gate_cfg_t cfg;
    pg_gate_t g;
    pg_gate_inputs_t in;
    uint64_t now = 0;
    pg_gate_cmd_t cmd = PG_CMD_NONE;
    unsigned ms;

    pg_gate_cfg_default(&cfg);
    pg_gate_init(&g, &cfg, now);
    memset(&in, 0, sizeof(in));
    in.loop_clear = 1;
    in.open_request = 1;
    pg_gate_step(&g, &cfg, &in, now);
    run_ticks(&g, &cfg, &in, &now, 700, &cmd);
    CHECK_EQ(g.state, PG_GATE_OPEN);

    in.open_request = 0;
    run_ticks(&g, &cfg, &in, &now, 1600, &cmd);   /* dwell expires       */
    CHECK_EQ(g.state, PG_GATE_CLOSING);

    run_ticks(&g, &cfg, &in, &now, 200, &cmd);    /* moving closed       */
    CHECK(g.position < PG_POS_OPEN);

    in.obstruction = 1;
    cmd = pg_gate_step(&g, &cfg, &in, now + 1000000ull);
    now += 1000000ull;
    CHECK_EQ(cmd, PG_CMD_REVERSE);
    CHECK_EQ(g.target, PG_POS_OPEN);
    CHECK_EQ(g.alarm, 1);
    CHECK_EQ(g.state, PG_GATE_OBSTRUCTED);

    run_ticks(&g, &cfg, &in, &now, 900, &cmd);
    CHECK_EQ(g.position, PG_POS_OPEN);
    CHECK_EQ(g.alarm, 1);                         /* still blocked       */

    in.obstruction = 0;
    run_ticks(&g, &cfg, &in, &now, 5, &cmd);
    CHECK_EQ(g.alarm, 0);
    CHECK_EQ(g.reverse_latched, 0);
    CHECK_EQ(g.state, PG_GATE_OPEN);

    /* And it must not close while the beam is blocked. */
    in.obstruction = 1;
    in.loop_clear = 1;
    run_ticks(&g, &cfg, &in, &now, 3000, &cmd);
    CHECK_EQ(g.position, PG_POS_OPEN);
    CHECK_EQ(g.state, PG_GATE_OBSTRUCTED);
}

static void test_gate_failsafe_and_timeout(void)
{
    pg_gate_cfg_t cfg;
    pg_gate_t g;
    pg_gate_inputs_t in;
    uint64_t now = 0;
    pg_gate_cmd_t cmd;
    unsigned ms;

    pg_gate_cfg_default(&cfg);
    pg_gate_init(&g, &cfg, now);
    memset(&in, 0, sizeof(in));
    in.loop_clear = 1;

    in.fail_safe = PG_FAULT_WATCHDOG;
    cmd = pg_gate_step(&g, &cfg, &in, now);
    CHECK_EQ(cmd, PG_CMD_FAILSAFE);
    CHECK_EQ(g.state, PG_GATE_FAULT);
    CHECK_EQ(g.alarm, 1);
    CHECK_EQ(g.target, PG_POS_OPEN);

    for (ms = 0; ms < 700; ms++) {
        now += 1000000ull;
        pg_gate_step(&g, &cfg, &in, now);
    }
    CHECK_EQ(g.position, PG_POS_OPEN);
    CHECK_EQ(g.state, PG_GATE_FAULT);             /* fault latched       */

    in.fail_safe = 0;
    pg_gate_clear_fault(&g, now);
    CHECK_EQ(g.fault, PG_FAULT_NONE);
    CHECK_EQ(g.alarm, 0);
    pg_gate_step(&g, &cfg, &in, now);
    CHECK(g.state == PG_GATE_OPEN || g.state == PG_GATE_OPENING);

    /* R5: a travel that cannot finish becomes a fault, not a hang. */
    pg_gate_cfg_default(&cfg);
    cfg.open_ms = 10000;
    cfg.travel_timeout_ms = 100;
    pg_gate_init(&g, &cfg, now);
    memset(&in, 0, sizeof(in));
    in.loop_clear = 1;
    in.open_request = 1;
    pg_gate_step(&g, &cfg, &in, now);
    for (ms = 0; ms < 150; ms++) {
        now += 1000000ull;
        cmd = pg_gate_step(&g, &cfg, &in, now);
    }
    CHECK_EQ(g.state, PG_GATE_FAULT);
    CHECK_EQ(g.fault, PG_FAULT_DEADLINE);
    CHECK_EQ(g.alarm, 1);
    CHECK_EQ(g.target, PG_POS_OPEN);
    (void)cmd;
}

static void test_app_flow(void)
{
    pg_app_cfg_t cfg;
    pg_app_t app;
    pg_status_t st;
    pg_event_t e;
    uint64_t t = 0;

    pg_app_cfg_default(&cfg);
    cfg.tick_hz = 1000;
    cfg.quiet = 1;
    pg_app_init(&app, &cfg, 0);

    e = ev(PG_EV_ARRIVAL, 0, 0, 1000000ull);
    pg_app_push(&app, &e, 1000000ull);
    pg_app_tick(&app, 2000000ull, 2000000ull);
    st = pg_app_status(&app, 2000000ull);
    CHECK_EQ(st.gate_state, PG_GATE_OPENING);
    CHECK_EQ(st.reactions, 1);
    CHECK_EQ(st.last_reaction_ns, 1000000ull);
    CHECK_EQ(st.deadline_misses, 0);

    /* Opening completes. */
    for (t = 3; t < 700; t++)
        pg_app_tick(&app, t * 1000000ull, t * 1000000ull);
    st = pg_app_status(&app, t * 1000000ull);
    CHECK_EQ(st.gate_state, PG_GATE_OPEN);

    e = ev(PG_EV_LOOP_CLEAR, 0, 0, t * 1000000ull);
    pg_app_push(&app, &e, e.t_ns);
    for (; t < 1000; t++)
        pg_app_tick(&app, t * 1000000ull, t * 1000000ull);
    st = pg_app_status(&app, t * 1000000ull);
    CHECK_EQ(st.gate_state, PG_GATE_OPEN);       /* dwelling            */

    for (; t < 2400; t++)
        pg_app_tick(&app, t * 1000000ull, t * 1000000ull);
    st = pg_app_status(&app, t * 1000000ull);
    CHECK(st.gate_state == PG_GATE_CLOSING || st.gate_state == PG_GATE_CLOSED);

    /* Force a fail-safe and make sure reset restores service. */
    pg_app_set_fault(&app, PG_FAULT_WATCHDOG);
    pg_app_tick(&app, t * 1000000ull, t * 1000000ull);
    st = pg_app_status(&app, t * 1000000ull);
    CHECK_EQ(st.fail_safe, PG_FAULT_WATCHDOG);
    CHECK_EQ(st.alarm, 1);
    pg_app_reset_fault(&app);
    st = pg_app_status(&app, t * 1000000ull);
    CHECK_EQ(st.fail_safe, PG_FAULT_NONE);
}

static void test_app_full_lot(void)
{
    pg_app_cfg_t cfg;
    pg_app_t app;
    pg_status_t st;
    pg_event_t e;
    unsigned i;

    pg_app_cfg_default(&cfg);
    cfg.quiet = 1;
    pg_app_init(&app, &cfg, 0);

    for (i = 0; i < PG_NUM_BAYS; i++) {
        e = ev(PG_EV_BAY, i, 1, 1000000ull);
        pg_app_push(&app, &e, e.t_ns);
    }
    pg_app_tick(&app, 2000000ull, 2000000ull);
    st = pg_app_status(&app, 2000000ull);
    CHECK_EQ(st.bays_occupied, PG_NUM_BAYS);
    CHECK_EQ(st.bays_free, 0);

    e = ev(PG_EV_ARRIVAL, 0, 0, 3000000ull);
    pg_app_push(&app, &e, e.t_ns);
    pg_app_tick(&app, 4000000ull, 4000000ull);
    st = pg_app_status(&app, 4000000ull);
    CHECK_EQ(st.denied, 1);
    CHECK_EQ(st.gate_state, PG_GATE_CLOSED);
}

static void test_watchdog(void)
{
    pg_app_cfg_t cfg;
    pg_app_t app;
    pg_status_t st;
    unsigned i;

    pg_app_cfg_default(&cfg);
    cfg.quiet = 1;
    pg_app_init(&app, &cfg, 0);

    pg_app_supervise(&app, 0);
    pg_app_supervise(&app, 0);
    st = pg_app_status(&app, 0);
    CHECK_EQ(st.fail_safe, PG_FAULT_NONE);
    pg_app_supervise(&app, 0);
    st = pg_app_status(&app, 0);
    CHECK_EQ(st.fail_safe, PG_FAULT_WATCHDOG);

    /* A running control loop must keep the watchdog quiet. */
    pg_app_init(&app, &cfg, 0);
    for (i = 0; i < 10; i++) {
        pg_app_tick(&app, (i + 1) * 1000000ull, (i + 1) * 1000000ull);
        pg_app_supervise(&app, (i + 1) * 1000000ull);
    }
    st = pg_app_status(&app, 10000000ull);
    CHECK_EQ(st.fail_safe, PG_FAULT_NONE);
}

int main(void)
{
    test_ring();
    test_bay();
    test_latency();
    test_gate_cycle();
    test_gate_obstruction();
    test_gate_failsafe_and_timeout();
    test_app_flow();
    test_app_full_lot();
    test_watchdog();

    printf("\n%d checks, %u failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
