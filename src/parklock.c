/*
 * ParkGate RT - controller process.
 *
 * Usage:
 *   parklock [--tick-hz=1000] [--duration=SEC] [--rt=on|off]
 *            [--stress=N] [--socket=PATH] [--quiet]
 *            [--open-ms=N] [--close-ms=N] [--dwell-ms=N] [--deadline-ms=N]
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "parkgate/pg_app.h"
#include "parkgate/pg_platform.h"

static void usage(const char *argv0)
{
    printf("usage: %s [options]\n"
           "  --tick-hz=N        control loop rate (default 1000)\n"
           "  --duration=SEC     exit after SEC seconds (default: until signal)\n"
           "  --rt=on|off        elevate control thread to real-time priority (default on)\n"
           "  --stress=N         start N CPU-hog threads at priority 55\n"
           "  --socket=PATH      host build: Unix socket path\n"
           "  --deadline-ms=N    safety reaction budget (default 50)\n"
           "  --open-ms=N        barrier full travel, closed->open (default 600)\n"
           "  --close-ms=N       barrier full travel, open->closed (default 800)\n"
           "  --dwell-ms=N       hold open after the loop clears (default 1500)\n"
           "  --quiet            do not log state transitions\n",
           argv0);
}

static int parse_int(const char *s, int *out)
{
    char *end = NULL;
    long v;

    if (s == NULL || *s == '\0')
        return -1;
    v = strtol(s, &end, 10);
    if (end == NULL || *end != '\0' || v < 0 || v > 1000000)
        return -1;
    *out = (int)v;
    return 0;
}

static const char *value_of(const char *arg, const char *name)
{
    size_t n = strlen(name);

    if (strncmp(arg, name, n) != 0)
        return NULL;
    if (arg[n] == '=')
        return arg + n + 1;
    return NULL;
}

static void *control_entry(void *arg)   { pg_app_control_loop((pg_app_t *)arg); return NULL; }
static void *supervisor_entry(void *arg){ pg_app_supervisor_loop((pg_app_t *)arg); return NULL; }
static void *stress_entry(void *arg)    { pg_app_stress_loop((pg_app_t *)arg); return NULL; }

static void print_summary(pg_app_t *app)
{
    pg_status_t s = pg_app_status(app, pg_now_ns());
    pg_info_t info = pg_app_info(app);

    printf("\n=== ParkGate RT summary (%s, %u Hz, rt=%s) ===\n",
           info.platform, s.tick_hz, s.rt_enabled ? "on" : "off");
    printf("  runtime          : %.1f s\n", (double)s.uptime_ns / 1e9);
    printf("  control ticks    : %llu\n", (unsigned long long)s.ticks);
    printf("  sensor events    : %llu\n", (unsigned long long)s.events);
    printf("  gate commands    : %llu\n", (unsigned long long)s.commands);
    printf("  safety reactions : %llu (last %.3f ms)\n",
           (unsigned long long)s.reactions, (double)s.last_reaction_ns / 1e6);
    printf("  reaction latency : p50 %.3f ms  p99 %.3f ms  max %.3f ms\n",
           (double)s.p50_ns / 1e6, (double)s.p99_ns / 1e6, (double)s.latency_max_ns / 1e6);
    printf("  deadline misses  : %llu\n", (unsigned long long)s.deadline_misses);
    printf("  cycle jitter max : %.3f ms\n", (double)s.cycle_max_ns / 1e6);
    printf("  bays             : %u/%u occupied, denied=%u\n",
           s.bays_occupied, s.bays_occupied + s.bays_free, s.denied);
    printf("  gate             : %s (pos %d), alarm=%u, fail_safe=%u\n",
           pg_gate_state_name((pg_gate_state_t)s.gate_state), s.gate_pos,
           s.alarm, s.fail_safe);
}

int main(int argc, char **argv)
{
    pg_app_cfg_t cfg;
    pg_app_t app;
    pthread_t ctl, sup, stress[8];
    const char *socket_path = NULL;
    int nstress = 0;
    int i, rc;

    pg_app_cfg_default(&cfg);

    for (i = 1; i < argc; i++) {
        const char *v;
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (strcmp(argv[i], "--quiet") == 0) {
            cfg.quiet = 1;
        } else if ((v = value_of(argv[i], "--tick-hz")) != NULL) {
            if (parse_int(v, &cfg.tick_hz) != 0 || cfg.tick_hz < 10 || cfg.tick_hz > 20000) {
                fprintf(stderr, "invalid --tick-hz\n");
                return 2;
            }
        } else if ((v = value_of(argv[i], "--duration")) != NULL) {
            parse_int(v, &cfg.duration_s);
        } else if ((v = value_of(argv[i], "--rt")) != NULL) {
            cfg.rt = (strcmp(v, "on") == 0 || strcmp(v, "1") == 0);
        } else if ((v = value_of(argv[i], "--stress")) != NULL) {
            parse_int(v, &nstress);
        } else if ((v = value_of(argv[i], "--socket")) != NULL) {
            socket_path = v;
        } else if ((v = value_of(argv[i], "--deadline-ms")) != NULL) {
            int ms = 50;
            parse_int(v, &ms);
            cfg.reaction_deadline_ns = (uint64_t)ms * 1000000ull;
        } else if ((v = value_of(argv[i], "--open-ms")) != NULL) {
            int ms = 600; parse_int(v, &ms); cfg.gate.open_ms = (uint32_t)ms;
        } else if ((v = value_of(argv[i], "--close-ms")) != NULL) {
            int ms = 800; parse_int(v, &ms); cfg.gate.close_ms = (uint32_t)ms;
        } else if ((v = value_of(argv[i], "--dwell-ms")) != NULL) {
            int ms = 1500; parse_int(v, &ms); cfg.gate.dwell_ms = (uint32_t)ms;
        } else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (socket_path != NULL)
        setenv("PARKGATE_SOCKET", socket_path, 1);
    if (nstress > 8)
        nstress = 8;

    pg_platform_block_signals();
    pg_app_init(&app, &cfg, pg_now_ns());

    if (pthread_create(&ctl, NULL, control_entry, &app) != 0) {
        perror("pthread_create(control)");
        return 1;
    }
    if (pthread_create(&sup, NULL, supervisor_entry, &app) != 0) {
        perror("pthread_create(supervisor)");
        return 1;
    }
    for (i = 0; i < nstress; i++)
        pthread_create(&stress[i], NULL, stress_entry, &app);

    rc = pg_platform_serve(&app);

    atomic_store(&app.stop, 1);
    pthread_join(ctl, NULL);
    pthread_join(sup, NULL);
    for (i = 0; i < nstress; i++)
        pthread_join(stress[i], NULL);

    print_summary(&app);
    return (rc == 0) ? 0 : 1;
}
