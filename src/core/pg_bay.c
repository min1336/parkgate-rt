/*
 * ParkGate RT - bay occupancy model.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>
#include "parkgate/pg_bay.h"

void pg_bay_init(pg_bay_t *b)
{
    memset(b, 0, sizeof(*b));
}

int pg_bay_apply(pg_bay_t *b, unsigned bay, unsigned occupied)
{
    unsigned v = occupied ? 1u : 0u;

    if (bay >= PG_NUM_BAYS)
        return 0;
    if (b->occupied[bay] == v)
        return 0;
    b->occupied[bay] = (uint8_t)v;
    if (v)
        b->occupied_count++;
    else if (b->occupied_count > 0)
        b->occupied_count--;
    return 1;
}

int pg_bay_has_free(const pg_bay_t *b)
{
    return b->occupied_count < PG_NUM_BAYS;
}

int pg_bay_admit(pg_bay_t *b)
{
    if (!pg_bay_has_free(b)) {
        b->denied++;
        return 0;
    }
    return 1;
}

uint32_t pg_bay_mask(const pg_bay_t *b)
{
    uint32_t m = 0;
    unsigned i;

    for (i = 0; i < PG_NUM_BAYS; i++)
        if (b->occupied[i])
            m |= 1u << i;
    return m;
}
