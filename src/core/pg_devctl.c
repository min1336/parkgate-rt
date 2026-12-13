/*
 * ParkGate RT - device control dispatch shared by both platforms.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <string.h>
#include "parkgate/pg_devctl.h"
#include "parkgate/pg_platform.h"

int pg_devctl(pg_app_t *a, uint32_t dcmd,
              const void *in, uint32_t inlen,
              void *out, uint32_t *outlen)
{
    switch (dcmd) {
    case PG_DCMD_GET_STATUS:
        if (out == NULL || outlen == NULL || *outlen < sizeof(pg_status_t))
            return EINVAL;
        *(pg_status_t *)out = pg_app_status(a, pg_now_ns());
        *outlen = (uint32_t)sizeof(pg_status_t);
        return 0;

    case PG_DCMD_GET_INFO:
        if (out == NULL || outlen == NULL || *outlen < sizeof(pg_info_t))
            return EINVAL;
        *(pg_info_t *)out = pg_app_info(a);
        *outlen = (uint32_t)sizeof(pg_info_t);
        return 0;

    case PG_DCMD_PUSH_EVENT: {
        pg_event_t ev;
        if (in == NULL || inlen < sizeof(ev))
            return EINVAL;
        memcpy(&ev, in, sizeof(ev));
        if (ev.kind == PG_EV_NONE || ev.kind > PG_EV_UNSTALL)
            return EINVAL;
        pg_app_push(a, &ev, pg_now_ns());
        if (outlen)
            *outlen = 0;
        return 0;
    }

    case PG_DCMD_SET_FAULT: {
        const pg_fault_cmd_t *cmd = in;
        pg_fault_cmd_t copy;

        if (in == NULL || inlen < sizeof(copy))
            return EINVAL;
        memcpy(&copy, cmd, sizeof(copy));
        if (copy.fault != 0)
            pg_app_set_fault(a, copy.fault);
        else
            pg_app_reset_fault(a);
        if (copy.dt_ms > 0) {
            pg_event_t ev;
            memset(&ev, 0, sizeof(ev));
            ev.kind = PG_EV_STALL;
            ev.value = (uint8_t)(copy.dt_ms > 255 ? 255 : copy.dt_ms);
            ev.t_ns = pg_now_ns();
            pg_app_push(a, &ev, ev.t_ns);
        }
        if (outlen)
            *outlen = 0;
        return 0;
    }

    case PG_DCMD_RESET:
        pg_app_reset_fault(a);
        if (outlen)
            *outlen = 0;
        return 0;

    default:
        return ENOSYS;
    }
}
