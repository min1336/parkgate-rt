/*
 * ParkGate RT - QNX 8.0 platform.
 *
 * QNX-specific mechanisms used here, all of them visible to a reviewer:
 *   - ChannelCreate() + dispatch_create_channel(): the application owns its
 *     channel so a shutdown pulse can wake dispatch_block().
 *   - resmgr_attach() + iofunc_func_init(): /dev/parkctl is a real resource
 *     manager, not a socket wrapper.
 *   - io_devctl handler: typed devctl() commands, _DEVCTL_DATA / SETIOV /
 *     _RESMGR_NPARTS reply construction.
 *   - SIGEV_PULSE_INIT() + timer_create() + MsgReceive(): the supervisor is
 *     woken by a kernel timer pulse, never by polling.
 *   - ConnectAttach() + MsgSendPulse(): asynchronous shutdown.
 *   - pthread_setschedparam(SCHED_FIFO) + mlockall(): deterministic control
 *     thread, no page faults in the loop.
 *   - pthread mutex with PTHREAD_PRIO_INHERIT (set in pg_app_init): the
 *     resource-manager thread cannot priority-invert the control thread.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <devctl.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/resmgr.h>
#include <sys/siginfo.h>
#include <sys/stat.h>

#include "parkgate/pg_platform.h"
#include "parkgate/pg_devctl.h"

#define PG_DEVICE_NAME       "/dev/parkctl"
#define PG_PULSE_SUPERVISOR  (_PULSE_CODE_MINAVAIL)
#define PG_PULSE_SHUTDOWN    (_PULSE_CODE_MINAVAIL + 1)

static pg_app_t *g_app;

static resmgr_connect_funcs_t g_connect_funcs;
static resmgr_io_funcs_t      g_io_funcs;
static iofunc_attr_t          g_attr;

static int     g_chid = -1;
static int     g_shutdown_coid = -1;
static int     g_sup_chid = -1;
static int     g_sup_coid = -1;
static timer_t g_sup_timer;
static uint64_t g_sup_period;

static void wake_dispatcher(void)
{
    if (g_shutdown_coid != -1) {
        MsgSendPulse(g_shutdown_coid, SIGEV_PULSE_PRIO_INHERIT,
                     PG_PULSE_SHUTDOWN, 0);
    }
}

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

/*
 * QNX priorities are 1..255 for FIFO threads. With --rt=off the control
 * thread is left at priority 1 (the lowest), which is what a design that
 * never asked for real-time scheduling ends up with; the competing
 * infotainment-style load always runs at PG_PRIO_STRESS (55).
 */
int pg_set_priority(int prio, int fifo)
{
    struct sched_param sp;
    int policy = SCHED_FIFO;
    int maxp = sched_get_priority_max(SCHED_FIFO);

    /* QNX 8.0 lets unprivileged threads use 1..63; 64 and above need
     * PROCMGR_AID_PRIORITY. Clamp instead of failing silently, so the
     * supervisor still outranks the control thread on a restricted image. */
    if (maxp > 1 && prio > maxp) {
        fprintf(stderr, "parkgate: priority %d clamped to %d "
                        "(sched_get_priority_max)\n", prio, maxp);
        prio = maxp;
    }
    if (prio < 1)
        prio = 1;

    memset(&sp, 0, sizeof(sp));
    sp.sched_priority = fifo ? prio : 1;
    if (pthread_setschedparam(pthread_self(), policy, &sp) != 0)
        return -1;
    return 0;
}

void pg_lock_memory(void)
{
    (void)mlockall(MCL_CURRENT | MCL_FUTURE);
}

const char *pg_platform_name(void)
{
    return "qnx";
}

void pg_platform_block_signals(void)
{
    sigset_t set;

    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
}

void pg_platform_wait_supervisor(uint64_t period_ns)
{
    struct sigevent ev;
    struct itimerspec its;
    struct _pulse pulse;

    if (g_sup_chid == -1) {
        g_sup_chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY);
        if (g_sup_chid == -1) {
            perror("ChannelCreate(supervisor)");
            pg_sleep_ns(period_ns);
            return;
        }
        g_sup_coid = ConnectAttach(0, 0, g_sup_chid, _NTO_SIDE_CHANNEL, 0);
        if (g_sup_coid == -1) {
            perror("ConnectAttach(supervisor)");
            pg_sleep_ns(period_ns);
            return;
        }
        SIGEV_PULSE_INIT(&ev, g_sup_coid, SIGEV_PULSE_PRIO_INHERIT,
                         PG_PULSE_SUPERVISOR, 0);
        if (timer_create(CLOCK_MONOTONIC, &ev, &g_sup_timer) == -1) {
            perror("timer_create");
            pg_sleep_ns(period_ns);
            return;
        }
    }
    if (g_sup_period != period_ns) {
        memset(&its, 0, sizeof(its));
        its.it_value.tv_sec = its.it_interval.tv_sec =
            (time_t)(period_ns / 1000000000ull);
        its.it_value.tv_nsec = its.it_interval.tv_nsec =
            (long)(period_ns % 1000000000ull);
        if (timer_settime(g_sup_timer, 0, &its, NULL) == -1)
            perror("timer_settime");
        g_sup_period = period_ns;
    }
    MsgReceive(g_sup_chid, &pulse, sizeof(pulse), NULL);
}

/* devctl() handler: the only place where client commands enter the app. */
static int pg_io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int sts;
    uint32_t outlen = 0;
    void *obuf;

    if ((sts = iofunc_devctl_default(ctp, msg, ocb)) != _RESMGR_DEFAULT)
        return sts;

    obuf = _DEVCTL_DATA(msg->o);

    switch (msg->i.dcmd) {
    case PG_DCMD_GET_STATUS:
        outlen = (uint32_t)sizeof(pg_status_t);
        sts = pg_devctl(g_app, msg->i.dcmd, NULL, 0, obuf, &outlen);
        break;
    case PG_DCMD_GET_INFO:
        outlen = (uint32_t)sizeof(pg_info_t);
        sts = pg_devctl(g_app, msg->i.dcmd, NULL, 0, obuf, &outlen);
        break;
    case PG_DCMD_PUSH_EVENT:
    case PG_DCMD_SET_FAULT:
        sts = pg_devctl(g_app, msg->i.dcmd, _DEVCTL_DATA(msg->i),
                        msg->i.nbytes, NULL, &outlen);
        break;
    case PG_DCMD_RESET:
        sts = pg_devctl(g_app, msg->i.dcmd, NULL, 0, NULL, &outlen);
        break;
    default:
        return ENOSYS;
    }
    if (sts != 0)
        return sts;

    memset(&msg->o, 0, sizeof(msg->o));
    msg->o.nbytes = outlen;
    SETIOV(ctp->iov, &msg->o, sizeof(msg->o) + outlen);
    return _RESMGR_NPARTS(1);
}

static void *duration_thread(void *arg)
{
    pg_app_t *a = arg;
    struct timespec ts;

    ts.tv_sec = a->cfg.duration_s;
    ts.tv_nsec = 0;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
    atomic_store(&a->stop, 1);
    wake_dispatcher();
    return NULL;
}

static void *signal_thread(void *arg)
{
    pg_app_t *a = arg;
    sigset_t set;
    int sig;

    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    if (sigwait(&set, &sig) == 0) {
        printf("\nparkgate: signal %d, shutting down\n", sig);
        fflush(stdout);
        atomic_store(&a->stop, 1);
        wake_dispatcher();
    }
    return NULL;
}

int pg_platform_serve(pg_app_t *a)
{
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    resmgr_attr_t rattr;
    pthread_t tid;
    pthread_t sig_tid;

    g_app = a;

    g_chid = ChannelCreate(_NTO_CHF_DISCONNECT | _NTO_CHF_UNBLOCK);
    if (g_chid == -1) {
        perror("ChannelCreate");
        return -1;
    }
    dpp = dispatch_create_channel(g_chid, DISPATCH_FLAG_NOLOCK);
    if (dpp == NULL) {
        perror("dispatch_create_channel");
        return -1;
    }

    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 4096;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect_funcs,
                     _RESMGR_IO_NFUNCS, &g_io_funcs);
    iofunc_attr_init(&g_attr, S_IFNAM | 0666, NULL, NULL);
    g_io_funcs.devctl = pg_io_devctl;

    if (resmgr_attach(dpp, &rattr, PG_DEVICE_NAME, _FTYPE_ANY, 0,
                      &g_connect_funcs, &g_io_funcs, &g_attr) == -1) {
        perror("resmgr_attach " PG_DEVICE_NAME);
        return -1;
    }

    ctp = dispatch_context_alloc(dpp);
    if (ctp == NULL) {
        perror("dispatch_context_alloc");
        return -1;
    }

    g_shutdown_coid = ConnectAttach(0, 0, g_chid, _NTO_SIDE_CHANNEL, 0);
    if (g_shutdown_coid == -1) {
        perror("ConnectAttach");
        return -1;
    }

    pthread_create(&sig_tid, NULL, signal_thread, a);
    if (a->cfg.duration_s > 0)
        pthread_create(&tid, NULL, duration_thread, a);

    /* Serve devctl() above ordinary work but below the control loop, so an
     * event burst is enqueued promptly without delaying the interlock. */
    pg_set_priority(PG_PRIO_RESMGR, 1);

    printf("parkgate: QNX resource manager ready at %s (%d Hz, rt=%s)\n",
           PG_DEVICE_NAME, a->cfg.tick_hz, a->cfg.rt ? "on" : "off");
    fflush(stdout);

    while (!atomic_load(&a->stop)) {
        ctp = dispatch_block(ctp);
        if (ctp == NULL) {
            if (errno == EINTR || atomic_load(&a->stop))
                break;
            perror("dispatch_block");
            return -1;
        }
        dispatch_handler(ctp);
    }
    return 0;
}
