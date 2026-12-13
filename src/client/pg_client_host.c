/*
 * ParkGate RT - host client (Unix domain socket).
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>

#include "parkgate/pg_devctl.h"
#include "parkgate/pg_socket_proto.h"

static const char *default_path(void)
{
    const char *p = getenv("PARKGATE_SOCKET");
    return (p && *p) ? p : PG_SOCKET_DEFAULT;
}

int pg_client_open(const pg_client_opts_t *opts)
{
    struct sockaddr_un addr;
    const char *path = (opts && opts->socket_path) ? opts->socket_path : default_path();
    int fd;

    if (strlen(path) >= sizeof(addr.sun_path))
        return -1;
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

void pg_client_close(int fd)
{
    if (fd >= 0)
        close(fd);
}

int pg_client_devctl(int fd, uint32_t dcmd,
                     const void *in, uint32_t inlen,
                     void *out, uint32_t *outlen)
{
    pg_sock_req_t req;
    pg_sock_rep_t rep;
    uint32_t outcap = (outlen != NULL) ? *outlen : 0;

    req.dcmd = dcmd;
    req.nbytes = inlen;
    if (pg_write_full(fd, &req, sizeof(req)) != 0)
        return EIO;
    if (inlen > 0 && pg_write_full(fd, in, inlen) != 0)
        return EIO;
    if (pg_read_full(fd, &rep, sizeof(rep)) != 0)
        return EIO;
    if (rep.status != 0)
        return (int)rep.status;
    if (rep.nbytes > 0) {
        if (out == NULL || rep.nbytes > outcap)
            return EINVAL;
        if (pg_read_full(fd, out, rep.nbytes) != 0)
            return EIO;
    }
    if (outlen != NULL)
        *outlen = rep.nbytes;
    return 0;
}
