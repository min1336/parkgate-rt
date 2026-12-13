/*
 * ParkGate RT - device control commands.
 *
 * The same command set is exposed through devctl() on QNX and through the
 * 8-byte-header Unix socket protocol on the host build. Keeping one command
 * table on both sides is what lets the host integration tests exercise the
 * exact handler that QNX runs.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_DEVCTL_H
#define PG_DEVCTL_H

#include <stdint.h>
#include "pg_app.h"
#include "pg_types.h"

#if defined(__QNX__)
#  include <devctl.h>
#  define PG_DCMD_GET_STATUS  __DIOF(_DCMD_MISC, 1, pg_status_t)
#  define PG_DCMD_PUSH_EVENT  __DIOT(_DCMD_MISC, 2, pg_event_t)
#  define PG_DCMD_SET_FAULT   __DIOT(_DCMD_MISC, 3, pg_fault_cmd_t)
#  define PG_DCMD_GET_INFO    __DIOF(_DCMD_MISC, 4, pg_info_t)
#  define PG_DCMD_RESET       __DION(_DCMD_MISC, 5)
#else
#  define PG_DCMD_GET_STATUS  0x80010100u
#  define PG_DCMD_PUSH_EVENT  0x40010200u
#  define PG_DCMD_SET_FAULT   0x40010300u
#  define PG_DCMD_GET_INFO    0x80010400u
#  define PG_DCMD_RESET       0x00010500u
#endif

/* Returns 0 on success or a positive errno value. */
int pg_devctl(pg_app_t *a, uint32_t dcmd,
              const void *in, uint32_t inlen,
              void *out, uint32_t *outlen);

typedef struct {
    const char *socket_path;   /* host build only                          */
} pg_client_opts_t;

/* Client side, shared by parkctl and the tests. */
int  pg_client_open(const pg_client_opts_t *opts);
void pg_client_close(int fd);
int  pg_client_devctl(int fd, uint32_t dcmd,
                      const void *in, uint32_t inlen,
                      void *out, uint32_t *outlen);

#endif /* PG_DEVCTL_H */
