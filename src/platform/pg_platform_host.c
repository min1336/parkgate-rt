/*
 * ParkGate RT - host platform (Linux/macOS CI build).
 *
 * This file exists so the *same* application core, command handler and
 * safety logic can be exercised end-to-end without QNX SDP installed. It is
 * not the deliverable target: the QNX platform file is. The CI build uses a
 * Unix domain socket where the QNX build uses a resource manager, and plain
 * POSIX scheduling where the QNX build uses SCHED_FIFO and pulses.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include "parkgate/pg_platform.h"
#include "parkgate/pg_devctl.h"
#include "parkgate/pg_socket_proto.h"

static volatile sig_atomic_t g_sig;

uint64_t pg_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void pg_sleep_until_ns(uint64_t deadline_ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(deadline_ns / 1000000000ull);
    ts.tv_nsec = (long)(deadline_ns % 1000000000ull);
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
        ;
}

void pg_sleep_ns(uint64_t ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ns / 1000000000ull);
    ts.tv_nsec = (long)(ns % 1000000000ull);
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

int pg_set_priority(int prio, int fifo)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = fifo ? prio : 0;
    if (pthread_setschedparam(pthread_self(), fifo ? SCHED_FIFO : SCHED_OTHER, &sp) != 0)
        return -1;
    return 0;
}

void pg_lock_memory(void)
{
    (void)mlockall(MCL_CURRENT | MCL_FUTURE);
}

const char *pg_platform_name(void)
{
    return "host";
}

void pg_platform_block_signals(void)
{
    /* Nothing to do: the host build uses plain signal handlers. */
}

void pg_platform_wait_supervisor(uint64_t period_ns)
{
    pg_sleep_ns(period_ns);
}

static void on_signal(int sig)
{
    (void)sig;
    g_sig = 1;
}

static int serve_conn(pg_app_t *a, int cfd)
{
    pg_sock_req_t req;
    pg_sock_rep_t rep;
    unsigned char inbuf[4096];
    unsigned char outbuf[4096];
    uint32_t outlen;
    int sts;

    while (!atomic_load(&a->stop)) {
        if (pg_read_full(cfd, &req, sizeof(req)) != 0)
            return 0;
        if (req.nbytes > sizeof(inbuf))
            return -1;
        if (req.nbytes > 0 && pg_read_full(cfd, inbuf, req.nbytes) != 0)
            return -1;

        outlen = sizeof(outbuf);
        sts = pg_devctl(a, req.dcmd, req.nbytes ? inbuf : NULL, req.nbytes,
                        outbuf, &outlen);
        rep.status = (int32_t)sts;
        rep.nbytes = (sts == 0) ? outlen : 0;
        if (pg_write_full(cfd, &rep, sizeof(rep)) != 0)
            return -1;
        if (rep.nbytes > 0 && pg_write_full(cfd, outbuf, rep.nbytes) != 0)
            return -1;
    }
    return 0;
}

typedef struct {
    pg_app_t *app;
    int       fd;
} pg_conn_t;

static void *conn_thread(void *arg)
{
    pg_conn_t *c = arg;

    serve_conn(c->app, c->fd);
    close(c->fd);
    free(c);
    return NULL;
}

int pg_platform_serve(pg_app_t *a)
{
    struct sockaddr_un addr;
    const char *path = getenv("PARKGATE_SOCKET");
    int lfd;
    uint64_t start = pg_now_ns();

    if (path == NULL || *path == '\0')
        path = PG_SOCKET_DEFAULT;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) {
        perror("socket");
        return -1;
    }
    unlink(path);
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(lfd);
        return -1;
    }
    if (listen(lfd, 8) < 0) {
        perror("listen");
        close(lfd);
        return -1;
    }
    printf("parkgate: host build listening on %s\n", path);
    fflush(stdout);

    while (!atomic_load(&a->stop)) {
        fd_set rfds;
        struct timeval tv;
        int rc;

        if (g_sig) {
            atomic_store(&a->stop, 1);
            break;
        }
        if (a->cfg.duration_s > 0 &&
            pg_now_ns() - start > (uint64_t)a->cfg.duration_s * 1000000000ull) {
            atomic_store(&a->stop, 1);
            break;
        }
        FD_ZERO(&rfds);
        FD_SET(lfd, &rfds);
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        rc = select(lfd + 1, &rfds, NULL, NULL, &tv);
        if (rc > 0 && FD_ISSET(lfd, &rfds)) {
            int cfd = accept(lfd, NULL, NULL);
            if (cfd >= 0) {
                /* One thread per client: `parkctl watch` must keep working
                 * while `parkctl sim` is driving the controller. */
                pg_conn_t *c = malloc(sizeof(*c));
                pthread_t tid;
                if (c != NULL) {
                    c->app = a;
                    c->fd = cfd;
                    if (pthread_create(&tid, NULL, conn_thread, c) == 0) {
                        pthread_detach(tid);
                        continue;
                    }
                    free(c);
                }
                close(cfd);
            }
        }
    }
    close(lfd);
    unlink(path);
    return 0;
}
