/*
 * ParkGate RT - QNX client: open() + devctl().
 *
 * A resource manager is a file: open() gives a connection ID, devctl() is a
 * MsgSend() to the server thread, and close() detaches it. This is the
 * canonical client for /dev/parkctl and needs no client library.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/iomsg.h>
#include <devctl.h>
#include <fcntl.h>

#include "parkgate/pg_devctl.h"

#ifndef PG_DEVICE_NAME
#  define PG_DEVICE_NAME "/dev/parkctl"
#endif

int pg_client_open(const pg_client_opts_t *opts)
{
    (void)opts;
    return open(PG_DEVICE_NAME, O_RDWR);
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
    void *buf;
    size_t nbytes;
    int sts;

    if (in != NULL && inlen > 0) {
        buf = (void *)in;              /* _DIOT: data flows to the server  */
        nbytes = inlen;
    } else {
        buf = out;                     /* _DIOF: server fills this buffer  */
        nbytes = (outlen != NULL) ? *outlen : 0;
    }
    sts = devctl(fd, (int)dcmd, buf, nbytes, NULL);
    if (sts != EOK)
        return sts;
    if (outlen != NULL && (in == NULL || inlen == 0))
        *outlen = (uint32_t)nbytes;
    return 0;
}
