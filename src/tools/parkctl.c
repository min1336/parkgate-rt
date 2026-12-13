/*
 * ParkGate RT - operator tool.
 *
 * On QNX this is an ordinary client of the /dev/parkctl resource manager:
 * open() + devctl(). The same binary logic on the host build talks to the CI
 * socket, which is how the integration tests drive the controller.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "parkgate/pg_devctl.h"
#include "parkgate/pg_gate.h"
#include "parkgate/pg_scenario.h"

static volatile sig_atomic_t g_stop;

static void on_sigint(int sig) { (void)sig; g_stop = 1; }

static void usage(const char *argv0)
{
    printf("usage: %s <command> [options]\n"
           "  info                       show build/target information\n"
           "  status                     one status snapshot\n"
           "  watch [--interval=MS]      live status (Ctrl-C to stop)\n"
           "  sim [--scenario=NAME] [--speed=F]   replay a sensor scenario\n"
           "  bench [--cycles=N]         run N open/obstruct/recover cycles\n"
           "  event KIND[:ARG]           send one event:\n"
           "                             arrival, loop-clear, obstruction, clear,\n"
           "                             bay:N:0|1, stall:MS\n"
           "  fault watchdog|jam|stall|none [--ms=MS]\n"
           "  scenarios                  list scenario names\n",
           argv0);
}

static void msleep(unsigned ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

static void fmt_ms(char *buf, size_t n, uint64_t ns)
{
    snprintf(buf, n, "%7.3f", (double)ns / 1e6);
}

static void print_status(int fd)
{
    pg_status_t s;
    pg_info_t info;
    uint32_t len = sizeof(s);
    int i;
    int filled;
    char p50[32], p99[32], mx[32];
    static const char *fault_name[] = { "none", "watchdog", "deadline", "sensor", "jam", "stall" };

    if (pg_client_devctl(fd, PG_DCMD_GET_STATUS, NULL, 0, &s, &len) != 0) {
        fprintf(stderr, "status failed\n");
        return;
    }
    len = sizeof(info);
    if (pg_client_devctl(fd, PG_DCMD_GET_INFO, NULL, 0, &info, &len) != 0)
        memset(&info, 0, sizeof(info));

    fmt_ms(p50, sizeof(p50), s.p50_ns);
    fmt_ms(p99, sizeof(p99), s.p99_ns);
    fmt_ms(mx, sizeof(mx), s.latency_max_ns);
    filled = (int)((long)s.gate_pos * 20 / 1000);

    printf("ParkGate RT | %s %s | %u Hz rt=%s\n", info.platform, info.build,
           s.tick_hz, s.rt_enabled ? "on" : "off");
    printf("+----------------------------------------------------------------+\n");
    printf("| gate  %-10s [", pg_gate_state_name((pg_gate_state_t)s.gate_state));
    for (i = 0; i < 20; i++)
        putchar(i < filled ? '#' : '.');
    printf("] %3d%%\n", (int)((long)s.gate_pos / 10));
    printf("| bays  ");
    for (i = 0; i < PG_NUM_BAYS; i++)
        printf("[%d]%-4s ", i + 1, (s.bay_mask & (1u << i)) ? "OCC" : "free");
    printf("  free %u/%u\n", s.bays_free, s.bays_free + s.bays_occupied);
    printf("| flow  events %-8llu commands %-8llu denied %u\n",
           (unsigned long long)s.events, (unsigned long long)s.commands, s.denied);
    printf("| react p50 %s  p99 %s  max %s ms\n", p50, p99, mx);
    printf("|       reactions %llu  last %s ms  deadline misses %llu\n",
           (unsigned long long)s.reactions, mx, (unsigned long long)s.deadline_misses);
    printf("| time  uptime %6.1f s  ticks %llu  jitter max %.3f ms\n",
           (double)s.uptime_ns / 1e9, (unsigned long long)s.ticks,
           (double)s.cycle_max_ns / 1e6);
    printf("| alarm %-3s  fail-safe: %s\n", s.alarm ? "ON" : "off",
           s.fail_safe < sizeof(fault_name) / sizeof(fault_name[0]) ? fault_name[s.fail_safe] : "?");
    printf("+----------------------------------------------------------------+\n");
}

static int send_event(int fd, pg_event_kind_t kind, unsigned bay, unsigned value, unsigned ttl_ms)
{
    pg_event_t ev;

    memset(&ev, 0, sizeof(ev));
    ev.kind = (uint16_t)kind;
    ev.bay = (uint8_t)bay;
    ev.value = (uint8_t)(ttl_ms > 0 ? ttl_ms : value);
    return pg_client_devctl(fd, PG_DCMD_PUSH_EVENT, &ev, sizeof(ev), NULL, NULL);
}

static int get_status(int fd, pg_status_t *st)
{
    uint32_t len = sizeof(*st);
    return pg_client_devctl(fd, PG_DCMD_GET_STATUS, NULL, 0, st, &len);
}

/* Wait until the gate reaches `want` (pg_gate_state_t) or the alarm clears. */
static int wait_gate(int fd, int want, int want_alarm, unsigned timeout_ms, pg_status_t *out)
{
    unsigned waited = 0;

    while (waited < timeout_ms) {
        pg_status_t st;
        if (get_status(fd, &st) == 0) {
            int alarm_ok = (want_alarm < 0) || ((int)st.alarm == want_alarm);
            if ((int)st.gate_state == want && alarm_ok) {
                if (out)
                    *out = st;
                return 0;
            }
        }
        msleep(5);
        waited += 5;
    }
    fprintf(stderr, "timeout waiting for gate=%d alarm=%d\n", want, want_alarm);
    return -1;
}

static int run_bench(int fd, unsigned cycles)
{
    unsigned i;

    for (i = 0; i < cycles; i++) {
        if (g_stop)
            break;
        send_event(fd, PG_EV_ARRIVAL, 0, 0, 0);
        if (wait_gate(fd, PG_GATE_OPEN, -1, 3000, NULL) != 0)
            return -1;
        send_event(fd, PG_EV_LOOP_CLEAR, 0, 0, 0);
        if (wait_gate(fd, PG_GATE_CLOSING, -1, 3000, NULL) != 0)
            return -1;
        msleep(20);
        send_event(fd, PG_EV_OBSTRUCTION, 0, 0, 0);
        if (wait_gate(fd, PG_GATE_OBSTRUCTED, 1, 1000, NULL) != 0)
            return -1;
        send_event(fd, PG_EV_CLEAR, 0, 0, 0);
        if (wait_gate(fd, PG_GATE_OPEN, 0, 3000, NULL) != 0)
            return -1;
        printf("cycle %u/%u ok\n", i + 1, cycles);
        fflush(stdout);
    }
    return 0;
}

static int run_sim(int fd, const char *name, double speed)
{
    const pg_scenario_t *sc = pg_scenario_find(name);
    size_t i;

    if (sc == NULL) {
        fprintf(stderr, "unknown scenario: %s\n", name);
        return -1;
    }
    printf("replaying '%s': %s\n", sc->name, sc->summary);
    for (i = 0; i < sc->count; i++) {
        const pg_script_step_t *st = &sc->steps[i];
        pg_event_t ev = st->ev;

        if (st->delay_ms > 0 && speed > 0.0)
            msleep((unsigned)((double)st->delay_ms / speed));
        if (g_stop)
            break;
        if (ev.kind == PG_EV_NONE)
            continue;
        ev.t_ns = 0;
        if (pg_client_devctl(fd, PG_DCMD_PUSH_EVENT, &ev, sizeof(ev), NULL, NULL) != 0) {
            fprintf(stderr, "send failed\n");
            return -1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *cmd;
    int fd;

    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }
    cmd = argv[1];
    if (strcmp(cmd, "scenarios") == 0) {
        pg_scenario_list();
        return 0;
    }

    fd = pg_client_open(NULL);
    if (fd < 0) {
        fprintf(stderr, "cannot connect to the controller (is parklock running?)\n");
        return 1;
    }

    if (strcmp(cmd, "info") == 0) {
        pg_info_t info;
        uint32_t len = sizeof(info);
        if (pg_client_devctl(fd, PG_DCMD_GET_INFO, NULL, 0, &info, &len) != 0)
            return 1;
        printf("ParkGate RT %s on %s (%u Hz, %u bays, rt=%s)\n",
               info.build, info.platform, info.tick_hz, info.num_bays,
               info.rt_enabled ? "on" : "off");
    } else if (strcmp(cmd, "status") == 0) {
        print_status(fd);
    } else if (strcmp(cmd, "watch") == 0) {
        unsigned interval = 200;
        int i;
        for (i = 2; i < argc; i++)
            if (strncmp(argv[i], "--interval=", 11) == 0)
                interval = (unsigned)atoi(argv[i] + 11);
        signal(SIGINT, on_sigint);
        while (!g_stop) {
            printf("\033[H\033[2J");
            print_status(fd);
            fflush(stdout);
            msleep(interval);
        }
    } else if (strcmp(cmd, "sim") == 0) {
        const char *sc = "arrival";
        double speed = 1.0;
        int i;
        for (i = 2; i < argc; i++) {
            if (strncmp(argv[i], "--scenario=", 11) == 0)
                sc = argv[i] + 11;
            else if (strncmp(argv[i], "--speed=", 8) == 0)
                speed = atof(argv[i] + 8);
        }
        signal(SIGINT, on_sigint);
        if (run_sim(fd, sc, speed) != 0)
            return 1;
    } else if (strcmp(cmd, "bench") == 0) {
        unsigned cycles = 6;
        int i;
        for (i = 2; i < argc; i++)
            if (strncmp(argv[i], "--cycles=", 9) == 0)
                cycles = (unsigned)atoi(argv[i] + 8);
        if (cycles == 0 || cycles > 1000)
            cycles = 6;
        signal(SIGINT, on_sigint);
        if (run_bench(fd, cycles) != 0)
            return 1;
    } else if (strcmp(cmd, "event") == 0) {
        const char *a = (argc > 2) ? argv[2] : "";
        if (strcmp(a, "arrival") == 0)
            return send_event(fd, PG_EV_ARRIVAL, 0, 0, 0) == 0 ? 0 : 1;
        if (strcmp(a, "loop-clear") == 0)
            return send_event(fd, PG_EV_LOOP_CLEAR, 0, 0, 0) == 0 ? 0 : 1;
        if (strcmp(a, "obstruction") == 0)
            return send_event(fd, PG_EV_OBSTRUCTION, 0, 0, 0) == 0 ? 0 : 1;
        if (strcmp(a, "clear") == 0)
            return send_event(fd, PG_EV_CLEAR, 0, 0, 0) == 0 ? 0 : 1;
        if (strncmp(a, "bay:", 4) == 0) {
            unsigned bay = 0, val = 0;
            if (sscanf(a + 4, "%u:%u", &bay, &val) != 2 || bay >= PG_NUM_BAYS) {
                fprintf(stderr, "usage: event bay:N:0|1\n");
                return 2;
            }
            return send_event(fd, PG_EV_BAY, bay, val, 0) == 0 ? 0 : 1;
        }
        if (strncmp(a, "stall:", 6) == 0)
            return send_event(fd, PG_EV_STALL, 0, 0, (unsigned)atoi(a + 6)) == 0 ? 0 : 1;
        fprintf(stderr, "unknown event: %s\n", a);
        return 2;
    } else if (strcmp(cmd, "fault") == 0) {
        pg_fault_cmd_t f;
        const char *a = (argc > 2) ? argv[2] : "";
        unsigned ms = 0;
        int i;

        for (i = 2; i < argc; i++)
            if (strncmp(argv[i], "--ms=", 5) == 0)
                ms = (unsigned)atoi(argv[i] + 5);
        memset(&f, 0, sizeof(f));
        if (strcmp(a, "watchdog") == 0) {
            f.fault = PG_FAULT_WATCHDOG;
        } else if (strcmp(a, "jam") == 0) {
            f.fault = PG_FAULT_JAM;
        } else if (strcmp(a, "stall") == 0) {
            f.fault = PG_FAULT_STALL;
        } else if (strcmp(a, "none") == 0) {
            f.fault = 0;
        } else {
            fprintf(stderr, "usage: fault watchdog|jam|stall|none [--ms=MS]\n");
            return 2;
        }
        f.dt_ms = (int32_t)ms;
        return pg_client_devctl(fd, PG_DCMD_SET_FAULT, &f, sizeof(f), NULL, NULL) == 0 ? 0 : 1;
    } else {
        usage(argv[0]);
        pg_client_close(fd);
        return 2;
    }

    pg_client_close(fd);
    return 0;
}
