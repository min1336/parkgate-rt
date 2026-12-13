/*
 * ParkGate RT - bay occupancy model.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_BAY_H
#define PG_BAY_H

#include <stdint.h>
#include "pg_types.h"

typedef struct {
    uint8_t  occupied[PG_NUM_BAYS];
    uint32_t occupied_count;
    uint32_t denied;          /* arrivals refused because no bay was free  */
} pg_bay_t;

void     pg_bay_init(pg_bay_t *b);
/* Apply a sensor edge. Returns 1 if the occupancy actually changed. */
int      pg_bay_apply(pg_bay_t *b, unsigned bay, unsigned occupied);
int      pg_bay_has_free(const pg_bay_t *b);
int      pg_bay_admit(pg_bay_t *b);          /* 1 = admitted, 0 = refused  */
uint32_t pg_bay_mask(const pg_bay_t *b);

#endif /* PG_BAY_H */
