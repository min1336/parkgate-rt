/*
 * ParkGate RT - host-build wire protocol.
 *
 * Only the Linux/macOS CI build uses this. On QNX the very same commands
 * travel as devctl() messages to the resource manager.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef PG_SOCKET_PROTO_H
#define PG_SOCKET_PROTO_H

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>

#define PG_SOCKET_DEFAULT "/tmp/parkgate.sock"

typedef struct {
    uint32_t dcmd;
    uint32_t nbytes;
} pg_sock_req_t;

typedef struct {
    int32_t  status;
    uint32_t nbytes;
} pg_sock_rep_t;

static inline int pg_write_full(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static inline int pg_read_full(int fd, void *buf, size_t len)
{
    char *p = buf;
    while (len > 0) {
        ssize_t n = read(fd, p, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

#endif /* PG_SOCKET_PROTO_H */
