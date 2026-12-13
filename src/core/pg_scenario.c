/*
 * ParkGate RT - scripted sensor scenarios used by the demo and by tests.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>
#include "parkgate/pg_scenario.h"

#define STEP(ms, k, b, v) { (ms), { (uint16_t)(k), (uint8_t)(b), (uint8_t)(v), 0, 0, 0 } }

/* One car, a normal cycle: sensor edge, arrival, loop clear, dwell, close. */
static const pg_script_step_t s_arrival[] = {
    STEP(200,  PG_EV_BAY, 1, 1),
    STEP(400,  PG_EV_ARRIVAL, 0, 0),
    STEP(2000, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(4000, PG_EV_NONE, 0, 0)
};

/* A pedestrian crosses while the barrier is closing. */
static const pg_script_step_t s_obstruction[] = {
    STEP(200,  PG_EV_BAY, 2, 1),
    STEP(300,  PG_EV_ARRIVAL, 0, 0),
    STEP(1800, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(1800, PG_EV_OBSTRUCTION, 0, 0),   /* 300 ms into the closing travel */
    STEP(700,  PG_EV_CLEAR, 0, 0),
    STEP(4000, PG_EV_NONE, 0, 0)
};

/* Six cars in 30 s, bays fill up and empty. */
static const pg_script_step_t s_rush[] = {
    STEP(100,  PG_EV_BAY, 0, 1),
    STEP(200,  PG_EV_ARRIVAL, 0, 0),
    STEP(1200, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(2600, PG_EV_BAY, 1, 1),
    STEP(100,  PG_EV_ARRIVAL, 0, 0),
    STEP(1200, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(2600, PG_EV_BAY, 2, 1),
    STEP(100,  PG_EV_ARRIVAL, 0, 0),
    STEP(1200, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(2600, PG_EV_BAY, 0, 0),
    STEP(100,  PG_EV_ARRIVAL, 0, 0),
    STEP(1200, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(2600, PG_EV_BAY, 3, 1),
    STEP(100,  PG_EV_ARRIVAL, 0, 0),
    STEP(1200, PG_EV_LOOP_CLEAR, 0, 0),
    STEP(3000, PG_EV_NONE, 0, 0)
};

/* Every bay occupied: the next arrival must be refused. */
static const pg_script_step_t s_full[] = {
    STEP(100, PG_EV_BAY, 0, 1),
    STEP(100, PG_EV_BAY, 1, 1),
    STEP(100, PG_EV_BAY, 2, 1),
    STEP(100, PG_EV_BAY, 3, 1),
    STEP(200, PG_EV_ARRIVAL, 0, 0),
    STEP(1000, PG_EV_NONE, 0, 0)
};

/* The control thread is blocked for 200 ms: the watchdog must fail safe. */
static const pg_script_step_t s_stall[] = {
    STEP(200, PG_EV_ARRIVAL, 0, 0),
    STEP(1200, PG_EV_STALL, 0, 200),
    STEP(1500, PG_EV_NONE, 0, 0)
};

static const pg_scenario_t g_scenarios[] = {
    { "arrival",     "one car, normal open/dwell/close cycle",     s_arrival,     sizeof(s_arrival) / sizeof(s_arrival[0]) },
    { "obstruction", "beam blocked while closing: immediate reverse", s_obstruction, sizeof(s_obstruction) / sizeof(s_obstruction[0]) },
    { "rush",        "five cars back to back, bays fill and empty", s_rush,        sizeof(s_rush) / sizeof(s_rush[0]) },
    { "full",        "lot full: arrival refused, gate stays shut",  s_full,        sizeof(s_full) / sizeof(s_full[0]) },
    { "stall",       "control thread stalls: watchdog fails safe",  s_stall,       sizeof(s_stall) / sizeof(s_stall[0]) }
};

const pg_scenario_t *pg_scenario_find(const char *name)
{
    size_t i;

    if (name == NULL)
        return NULL;
    for (i = 0; i < sizeof(g_scenarios) / sizeof(g_scenarios[0]); i++)
        if (strcmp(g_scenarios[i].name, name) == 0)
            return &g_scenarios[i];
    return NULL;
}

void pg_scenario_list(void)
{
    size_t i;

    for (i = 0; i < sizeof(g_scenarios) / sizeof(g_scenarios[0]); i++)
        printf("  %-12s %s\n", g_scenarios[i].name, g_scenarios[i].summary);
}
