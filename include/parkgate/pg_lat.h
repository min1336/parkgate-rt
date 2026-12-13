/*
 * ParkGate RT - latency histogram and deadline accounting.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_LAT_H
#define PG_LAT_H

#include <stdint.h>
#include "pg_types.h"

typedef struct {
    uint64_t v[PG_LAT_CAPACITY];
    uint32_t n;          /* number of stored samples (saturating)          */
    uint32_t next;       /* next slot to overwrite once n == capacity      */
    uint64_t max;
    uint64_t sum;
    uint64_t count;      /* total samples ever added                       */
} pg_lat_t;

void     pg_lat_init(pg_lat_t *l);
void     pg_lat_add(pg_lat_t *l, uint64_t ns);
uint64_t pg_lat_percentile(const pg_lat_t *l, unsigned pct);  /* 0..100, 0 if empty */
uint64_t pg_lat_max(const pg_lat_t *l);
uint32_t pg_lat_count(const pg_lat_t *l);

/* Deadline accounting: a sample is a miss when it exceeds the budget. */
typedef struct {
    uint64_t deadline_ns;
    uint64_t misses;
    uint64_t checked;
} pg_deadline_t;

void pg_deadline_init(pg_deadline_t *d, uint64_t budget_ns);
int  pg_deadline_check(pg_deadline_t *d, uint64_t sample_ns); /* 1 = on time */

#endif /* PG_LAT_H */
