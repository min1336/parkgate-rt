/*
 * ParkGate RT - platform boundary.
 *
 * Exactly two files implement this interface:
 *   src/platform/pg_platform_qnx.c   QNX 8.0 (resource manager, pulses, FIFO)
 *   src/platform/pg_platform_host.c  Linux/macOS (Unix socket, clock_nanosleep)
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_PLATFORM_H
#define PG_PLATFORM_H

#include <stdint.h>
#include "pg_app.h"

uint64_t    pg_now_ns(void);
void        pg_sleep_until_ns(uint64_t deadline_ns);
void        pg_sleep_ns(uint64_t ns);
int         pg_set_priority(int prio, int fifo);
void        pg_lock_memory(void);
const char *pg_platform_name(void);

/* Block SIGINT/SIGTERM before any thread is created (QNX uses sigwait). */
void        pg_platform_block_signals(void);

/* Serve the external command interface until a->stop is set. */
int         pg_platform_serve(pg_app_t *a);

/* Block for one supervisor period. QNX: SIGEV_PULSE timer + MsgReceive(). */
void        pg_platform_wait_supervisor(uint64_t period_ns);

#endif /* PG_PLATFORM_H */
