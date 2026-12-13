/*
 * ParkGate RT - scripted sensor scenarios.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_SCENARIO_H
#define PG_SCENARIO_H

#include <stddef.h>
#include "pg_types.h"

typedef struct {
    uint32_t   delay_ms;      /* relative to the previous step              */
    pg_event_t ev;
} pg_script_step_t;

typedef struct {
    const char         *name;
    const char         *summary;
    const pg_script_step_t *steps;
    size_t              count;
} pg_scenario_t;

const pg_scenario_t *pg_scenario_find(const char *name);
void                 pg_scenario_list(void);

#endif /* PG_SCENARIO_H */
