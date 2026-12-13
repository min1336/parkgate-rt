/*
 * ParkGate RT - latency histogram and deadline accounting.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdlib.h>
#include <string.h>
#include "parkgate/pg_lat.h"

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a;
    uint64_t y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

void pg_lat_init(pg_lat_t *l)
{
    memset(l, 0, sizeof(*l));
}

void pg_lat_add(pg_lat_t *l, uint64_t ns)
{
    l->v[l->next] = ns;
    l->next = (l->next + 1) % PG_LAT_CAPACITY;
    if (l->n < PG_LAT_CAPACITY)
        l->n++;
    if (ns > l->max)
        l->max = ns;
    l->sum += ns;
    l->count++;
}

uint64_t pg_lat_percentile(const pg_lat_t *l, unsigned pct)
{
    uint64_t *copy;
    uint64_t result;
    unsigned idx;

    if (l->n == 0)
        return 0;
    if (pct > 100)
        pct = 100;

    copy = malloc(sizeof(uint64_t) * l->n);
    if (copy == NULL)             /* status query degrades, never crashes */
        return l->max;
    memcpy(copy, l->v, sizeof(uint64_t) * l->n);
    qsort(copy, l->n, sizeof(uint64_t), cmp_u64);

    /* Nearest-rank percentile: rank = ceil(pct/100 * n), 1-based. */
    idx = (unsigned)(((uint64_t)pct * l->n + 99) / 100);
    if (idx == 0)
        idx = 1;
    if (idx > l->n)
        idx = l->n;
    result = copy[idx - 1];
    free(copy);
    return result;
}

uint64_t pg_lat_max(const pg_lat_t *l)
{
    return l->max;
}

uint32_t pg_lat_count(const pg_lat_t *l)
{
    return l->n;
}

void pg_deadline_init(pg_deadline_t *d, uint64_t budget_ns)
{
    d->deadline_ns = budget_ns;
    d->misses = 0;
    d->checked = 0;
}

int pg_deadline_check(pg_deadline_t *d, uint64_t sample_ns)
{
    d->checked++;
    if (sample_ns > d->deadline_ns) {
        d->misses++;
        return 0;
    }
    return 1;
}
