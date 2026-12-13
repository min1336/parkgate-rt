/*
 * ParkGate RT - single-producer / single-consumer ring implementation.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include "parkgate/pg_ring.h"

void pg_ring_init(pg_ring_t *r)
{
    atomic_store_explicit(&r->head, 0, memory_order_relaxed);
    atomic_store_explicit(&r->tail, 0, memory_order_relaxed);
    atomic_store_explicit(&r->pushed, 0, memory_order_relaxed);
    atomic_store_explicit(&r->dropped, 0, memory_order_relaxed);
}

int pg_ring_push(pg_ring_t *r, const pg_event_t *ev)
{
    uint32_t head = atomic_load_explicit(&r->head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_acquire);

    if ((uint32_t)(head - tail) >= PG_RING_CAPACITY) {
        atomic_fetch_add_explicit(&r->dropped, 1, memory_order_relaxed);
        return 0;
    }
    r->buf[head % PG_RING_CAPACITY] = *ev;
    atomic_store_explicit(&r->head, head + 1, memory_order_release);
    atomic_fetch_add_explicit(&r->pushed, 1, memory_order_relaxed);
    return 1;
}

int pg_ring_pop(pg_ring_t *r, pg_event_t *out)
{
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&r->head, memory_order_acquire);

    if (head == tail)
        return 0;
    *out = r->buf[tail % PG_RING_CAPACITY];
    atomic_store_explicit(&r->tail, tail + 1, memory_order_release);
    return 1;
}

uint32_t pg_ring_depth(const pg_ring_t *r)
{
    uint32_t head = atomic_load_explicit(&r->head, memory_order_acquire);
    uint32_t tail = atomic_load_explicit(&r->tail, memory_order_acquire);
    return head - tail;
}

uint64_t pg_ring_dropped(const pg_ring_t *r)
{
    return atomic_load_explicit(&r->dropped, memory_order_relaxed);
}
