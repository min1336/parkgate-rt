# Codelab: a real-time QNX 8.0 resource manager in 45 minutes

**Written for the QNX Global Hackathon 2026 (submission period, December 2026).**
You will build a small but complete QNX 8.0 service: a resource manager at
`/dev/rtdemo` that serves a counter over `devctl()`, a `SCHED_FIFO` control
thread that ticks every millisecond, and a pulse-driven supervisor that notices
when the control thread stops. Then you will measure it in QEMU and watch a
competing CPU load fail to disturb it.

Everything here runs on a normal x86-64 Ubuntu machine (or WSL2 Ubuntu) with no
target hardware.

- **Time:** 45–60 minutes, most of it downloads
- **Prerequisites:** Ubuntu 22.04/24.04 (WSL2 works), ~8 GB free disk, a free
  myQNX account and a QNX Everywhere licence
- **What you need to know:** C, basic POSIX threads

---

## 0. Why a resource manager

On QNX, a device is a path. `/dev/parkctl`, `/dev/ser1`, `/dev/rtdemo` — clients
open the path and call `devctl()`, `read()`, `write()`. They do not link your
library, do not care which process serves them, and cannot tell whether the
server is a driver, a simulator or a control loop. That is the microkernel deal:
a service is a name plus a message protocol.

The cost of that deal is that you have to implement the protocol correctly. The
reward is that any tool on the system — a shell script, an HMI, another
process — can talk to your service without a client library.

---

## 1. Install QNX SDP 8.0 (10 minutes + download)

1. Create a myQNX account and request the free **QNX Everywhere** licence:
   <https://qnx.software/en/developers/get-started/qnx-everywhere>, accept it in
   the License Manager and deploy it to your own account.
2. Download **QNX Software Center 2.0.4 — Linux Hosts**
   (`qnx-setup-2.0.4-…-linux.run`, ~100 MB) from the myQNX download area and
   install it headlessly:
3. Activate the licence and install the SDP:

```bash
mkdir -p ~/qnxinstall
chmod +x qnx-setup-*.run
./qnx-setup-*.run force-override disable-auto-start agree-to-license-terms ~/qnxinstall
Q=$(find ~/qnxinstall -name qnxsoftwarecenter_clt | head -1)

# the deployed licence, synced into ~/.qnx/license/licenses
"$Q" -syncLicenseKeys -activateAll -listLicenseKeys

# if that lists nothing, add the key itself (5 blocks, not the serial number)
"$Q" -addLicenseKey '<LICENSE_KEY>'

# full mirror, then the baseline and the QEMU BSP
"$Q" -mirror
"$Q" -installBaseline com.qnx.qnx800 -destination ~/qnx800
"$Q" -installPackage com.qnx.qnx800.quickstart.qemu -destination ~/qnx800

echo 'source ~/qnx800/qnxsdp-env.sh' >> ~/.bashrc
source ~/qnx800/qnxsdp-env.sh
```

Three pitfalls that other developers hit with this installer, kept here
instead of in a footnote: the CLI login can fail while the web login works (the
licence-key route above bypasses it); `-mirrorBaseline` alone leaves the QEMU
BSP invisible, so use `-mirror`; and `qcc` reports "no valid licence" when the
licence files are not under the home directory of the user running the build.

Check it:

```bash
qcc -V                 # lists gcc_ntox86_64 and friends
which mkqnximage       # ~/qnx800/host/linux/x86_64/usr/bin/mkqnximage
```

> **Gotcha:** SDP 8.0 host support is x86-64 Linux (glibc) and x86-64 Windows
> only. On Apple silicon you need an x86-64 Linux VM; WSL2 is the easy path.

---

## 2. Boot a QNX guest (5 minutes)

```bash
mkdir -p ~/qnx-images/rtdemo && cd ~/qnx-images/rtdemo
mkqnximage --type=qemu --arch=x86_64 --hostname=rtdemo \
           --ssh-ident="$HOME/.ssh/id_ed25519.pub" --cpu=2 --ram=2G --build
mkqnximage --type=qemu --run -h        # -h = headless, runs in background
mkqnximage --type=qemu --getip         # prints the guest IP
```

Log in (the image's root password is `root`):

```bash
ssh root@<guest-ip>
uname -a            # QNX ... 8.0.0 ... x86_64
```

> **Gotcha:** `--ssh-ident` must point to the **public** key. Without it you can
> still log in with the password, but `scp` is much less pleasant.

---

## 3. Hello, target (3 minutes)

On the host, build for the QNX target — not for Linux:

```bash
cat > hello.c <<'EOF'
#include <stdio.h>
int main(void) { printf("hello from QNX\n"); return 0; }
EOF
qcc -V gcc_ntox86_64 -o hello hello.c
file hello            # interpreter must be /usr/lib/ldqnx-64.so.2
scp hello root@<guest-ip>:/data/
```

On the guest: `/data/hello`.

If the interpreter is `/lib64/ld-linux-x86-64.so.2`, you built a host binary; add the `-V` variant.

---

## 4. Your first resource manager (15 minutes)

`/dev/rtdemo` will support one command:

| command | direction | payload |
|---|---|---|
| `DCMD_GET_TICKS` | get | `uint64_t` — control ticks since start |

Create `rtdemo.c`:

```c
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <devctl.h>
#include <sys/dispatch.h>
#include <sys/mman.h>          /* mlockall() */
#include <sys/iofunc.h>
#include <sys/neutrino.h>

#define DCMD_GET_TICKS __DIOF(_DCMD_MISC, 1, uint64_t)

static volatile uint64_t g_ticks;
static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t      io_funcs;
static iofunc_attr_t          attr;
static int                    g_chid;

/* Called for every devctl() a client sends to /dev/rtdemo. */
static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int sts;
    uint64_t *out;

    if ((sts = iofunc_devctl_default(ctp, msg, ocb)) != _RESMGR_DEFAULT)
        return sts;

    if (msg->i.dcmd != DCMD_GET_TICKS)
        return ENOSYS;

    out = _DEVCTL_DATA(msg->o);
    *out = __atomic_load_n(&g_ticks, __ATOMIC_RELAXED);

    memset(&msg->o, 0, sizeof(msg->o));
    msg->o.nbytes = sizeof(*out);
    SETIOV(ctp->iov, &msg->o, sizeof(msg->o) + sizeof(*out));
    return _RESMGR_NPARTS(1);
}

int main(void)
{
    dispatch_t *dpp;
    dispatch_context_t *ctp;
    resmgr_attr_t rattr;

    /* Own the channel so we can wake dispatch_block() with a pulse later. */
    g_chid = ChannelCreate(_NTO_CHF_DISCONNECT | _NTO_CHF_UNBLOCK);
    dpp = dispatch_create_channel(g_chid, DISPATCH_FLAG_NOLOCK);
    if (dpp == NULL) { perror("dispatch_create_channel"); return 1; }

    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 1024;         /* big enough for our reply          */

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);
    io_funcs.devctl = io_devctl;

    if (resmgr_attach(dpp, &rattr, "/dev/rtdemo", _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &attr) == -1) {
        perror("resmgr_attach"); return 1;
    }
    ctp = dispatch_context_alloc(dpp);

    /* A 1 kHz real-time thread: every tick, one increment. */
    struct sched_param sp = { .sched_priority = 62 };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    for (;;) {
        struct timespec next;
        clock_gettime(CLOCK_MONOTONIC, &next);
        next.tv_nsec += 1000000;                       /* 1 ms             */
        if (next.tv_nsec >= 1000000000) { next.tv_sec++; next.tv_nsec -= 1000000000; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        __atomic_add_fetch(&g_ticks, 1, __ATOMIC_RELAXED);

        /* Serve any pending devctl() without blocking. */
        while ((ctp = dispatch_block(ctp)) != NULL)
            dispatch_handler(ctp);
    }
}
```

**This version is deliberately wrong in one place.** `dispatch_block()` blocks
until a message arrives, so `g_ticks` only advances when a client happens to
talk to the service. Run it and you will see the counter freeze between
requests. The fix is the next section: move the dispatch loop into its own
thread and make the control thread a separate `SCHED_FIFO` thread. That is not
a trick — it is the architecture every real QNX service uses.

Build and run what you have, to see the failure:

```bash
qcc -V gcc_ntox86_64 -o rtdemo rtdemo.c -lsocket
scp rtdemo root@<guest-ip>:/data/
# on the guest
/data/rtdemo &
```

And a one-line client:

```bash
cat > getticks.c <<'EOF'
#include <devctl.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/neutrino.h>
#define DCMD_GET_TICKS __DIOF(_DCMD_MISC, 1, uint64_t)
int main(void) {
    uint64_t t = 0;
    int fd = open("/dev/rtdemo", O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }
    if (devctl(fd, DCMD_GET_TICKS, &t, sizeof t, NULL) != EOK) { perror("devctl"); return 1; }
    printf("%llu\n", (unsigned long long)t);
    return 0;
}
EOF
qcc -V gcc_ntox86_64 -o getticks getticks.c
scp getticks root@<guest-ip>:/data/
```

Run `/data/getticks` twice with a pause between. The counter barely moves.

---

## 5. Make it real: dispatch thread + control thread + supervisor (15 minutes)

Three changes:

1. **Dispatch in its own thread** (default priority). It only enqueues work.
2. **Control thread** at `SCHED_FIFO` 62, sleeping on absolute deadlines, doing
   the actual work and publishing the result atomically.
3. **Supervisor** at `SCHED_FIFO` 65, woken by a 20 ms timer pulse. If the
   control thread has not advanced for three periods, it declares a fault.

Replace `main()` with:

```c
static volatile int g_stop;
static volatile uint64_t g_heartbeat;
static volatile uint64_t g_max_late;      /* used again in section 6 */

static void *control_thread(void *arg)
{
    struct sched_param sp = { .sched_priority = 62 };
    struct timespec next;
    (void)arg;

    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    mlockall(MCL_CURRENT | MCL_FUTURE);
    clock_gettime(CLOCK_MONOTONIC, &next);

    while (!g_stop) {
        next.tv_nsec += 1000000;
        if (next.tv_nsec >= 1000000000) { next.tv_sec++; next.tv_nsec -= 1000000000; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        __atomic_add_fetch(&g_ticks, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&g_heartbeat, 1, __ATOMIC_RELEASE);
    }
    return NULL;
}

static void *supervisor_thread(void *arg)
{
    struct sched_param sp = { .sched_priority = 65 };
    struct sigevent ev;
    struct itimerspec its = {0};
    struct _pulse pulse;
    timer_t tid;
    int chid, coid;
    uint64_t last = 0;
    unsigned stalled = 0;
    (void)arg;

    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY);
    coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, _PULSE_CODE_MINAVAIL, 0);
    timer_create(CLOCK_MONOTONIC, &ev, &tid);
    its.it_value.tv_nsec = its.it_interval.tv_nsec = 20000000;   /* 20 ms */
    timer_settime(tid, 0, &its, NULL);

    while (!g_stop) {
        uint64_t now;
        MsgReceive(chid, &pulse, sizeof pulse, NULL);
        now = __atomic_load_n(&g_ticks, __ATOMIC_ACQUIRE);
        if (now == last) {
            if (++stalled >= 3)
                printf("SUPERVISOR: control thread stalled for %u periods\n", stalled);
        } else {
            stalled = 0;
            last = now;
        }
    }
    return NULL;
}

static void *dispatch_thread(void *arg)
{
    dispatch_t *dpp = arg;
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    while (!g_stop) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            if (errno == EINTR) continue;
            break;
        }
        dispatch_handler(ctp);
    }
    return NULL;
}

int main(void)
{
    dispatch_t *dpp;
    resmgr_attr_t rattr;
    pthread_t ctl, sup, disp;

    g_chid = ChannelCreate(_NTO_CHF_DISCONNECT | _NTO_CHF_UNBLOCK);
    dpp = dispatch_create_channel(g_chid, DISPATCH_FLAG_NOLOCK);
    if (dpp == NULL) { perror("dispatch_create_channel"); return 1; }

    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 1024;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);
    io_funcs.devctl = io_devctl;

    if (resmgr_attach(dpp, &rattr, "/dev/rtdemo", _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &attr) == -1) {
        perror("resmgr_attach"); return 1;
    }

    pthread_create(&disp, NULL, dispatch_thread, dpp);
    pthread_create(&ctl, NULL, control_thread, NULL);
    pthread_create(&sup, NULL, supervisor_thread, NULL);

    /* Ctrl-C sets g_stop; never rely on the default SIGINT action here. */
    while (!g_stop)
        pause();

    pthread_join(ctl, NULL);
    return 0;
}
```

Build, copy, run:

```bash
qcc -V gcc_ntox86_64 -o rtdemo rtdemo.c -lsocket -pthread
scp rtdemo root@<guest-ip>:/data/
# on the guest
/data/rtdemo &
sleep 1
/data/getticks          # a real counter now
/data/getticks          # bigger
```

**Checkpoint:** two `getticks` calls one second apart should differ by roughly
1000.

---

## 6. Measure it (5 minutes)

Add a second command that reports the control thread's worst lateness. The
control thread records, on every tick, `now - expected`; the command returns the
maximum. Then run the same binary with the control thread at priority 1 instead
of 62 and compare — that is the whole point of an RTOS in one table.

```c
/* in control_thread, after clock_nanosleep */
struct timespec actual;
uint64_t late_ns;
clock_gettime(CLOCK_MONOTONIC, &actual);
late_ns = (actual.tv_sec - next.tv_sec) * 1000000000ull
        + (actual.tv_nsec - next.tv_nsec);
if (late_ns > g_max_late) __atomic_store_n(&g_max_late, late_ns, __ATOMIC_RELAXED);
```

Start a CPU hog at `SCHED_FIFO` 55 in a fourth thread, run for 10 seconds, and
compare `g_max_late` with the control thread at 62 versus at 1. On QEMU with a
single vCPU the difference is stark; with many vCPUs the hog and the control
thread may land on different cores, so build the image with `--cpu=1` if you
want the clearest result.

**What success looks like:** with the control thread at 62, lateness stays in
the tens of microseconds on an idle guest; with it at 1 and a hog at 55, ticks
are delayed by milliseconds. Same code, same machine, one number changed.

---

## 7. Pitfalls that will cost you an hour

| Symptom | Cause | Fix |
|---|---|---|
| `resmgr_attach` fails with `ENOENT` | Parent path does not exist | Attach `/dev/...` after `devc-ser...`/`procnto` created `/dev`, or attach a path you own |
| Client's `devctl` returns `ENOTTY` | Handler returned `ENOSYS` or `_RESMGR_DEFAULT` | Check `msg->i.dcmd` values match between client and server |
| `devctl` succeeds but the payload is garbage | Reply built in the wrong buffer | Write to `_DEVCTL_DATA(msg->o)` and `memset(&msg->o, 0, sizeof msg->o)` **after** filling the payload |
| Server dies on the first big reply | `msg_max_size` too small | Set `rattr.msg_max_size` to at least `sizeof(io_devctl_t) + payload` |
| `dispatch_block` never returns after Ctrl-C | Nothing woke the channel | Send a pulse with `MsgSendPulse()` on shutdown |
| `pthread_setschedparam` fails with `EPERM` | Not allowed to raise priority | Run as root in the demo image |
| Binary runs but `/dev/rtdemo` is missing | You copied a Linux binary | `qcc -V gcc_ntox86_64`, then `file` it |
| Latency looks terrible | QEMU host is overloaded | Close the laptop's other VMs; use `--cpu=2` and a quiet host |

---

## 8. Where to go next

- Wrap the counter in a real state machine (this is what
  [ParkGate RT](../README.md) does with a barrier gate).
- Add `read()` so `cat /dev/rtdemo` prints a status block.
- Add `select_attach()` so the HMI gets notified instead of polling.
- Move the control thread to a `SCHED_SPORADIC` budget if you need to bound its
  CPU share as well as its latency.
- Read the QNX *Writing a Resource Manager* guide for the full `iofunc` layer —
  it is the best documentation QNX ships.

If you build something with this codelab, the ParkGate RT repository is a worked
example of the same pattern with a safety interlock, a watchdog and a host test
harness.
