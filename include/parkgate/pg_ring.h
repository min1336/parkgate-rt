/*
 * ParkGate RT - single-producer / single-consumer event ring.
 *
 * The sensor path (resource-manager thread) is the only producer; the
 * control thread is the only consumer. Push never blocks the sensor: if the
 * ring is full the event is counted as dropped instead of stalling the
 * driver, and the controller raises PG_FAULT_SENSOR on the next tick.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_RING_H
#define PG_RING_H

#include <stdatomic.h>
#include "pg_types.h"

typedef struct {
    pg_event_t       buf[PG_RING_CAPACITY];
    _Atomic uint32_t head;       /* producer index                        */
    _Atomic uint32_t tail;       /* consumer index                        */
    _Atomic uint64_t pushed;
    _Atomic uint64_t dropped;
} pg_ring_t;

void     pg_ring_init(pg_ring_t *r);
int      pg_ring_push(pg_ring_t *r, const pg_event_t *ev);  /* 1 ok, 0 full */
int      pg_ring_pop(pg_ring_t *r, pg_event_t *out);        /* 1 ok, 0 empty */
uint32_t pg_ring_depth(const pg_ring_t *r);
uint64_t pg_ring_dropped(const pg_ring_t *r);

#endif /* PG_RING_H */
