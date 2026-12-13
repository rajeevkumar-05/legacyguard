/*
 * lg_plugin_csv - second example plugin (the codelab's "your turn" exercise,
 * step 10): appends the device's state to a CSV file every 10 s.
 *
 * Like lg_plugin_alarm it is a separate QNX process with its own uid (1005)
 * and READ-ONLY access in config/access.conf. It opens its file while still
 * root, then drops every privilege and only ever asks the guard for status.
 *
 *   lg_plugin_csv [--uid N] [--period-ms N] [--out FILE]
 */
#define _GNU_SOURCE
#include "../common/lg_common.h"
#include "../common/lg_ipc.h"
#include "../common/lg_protocol.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WHO "plugin/csv"

int main(int argc, char **argv)
{
    int uid = 1005, period = 10000;
    const char *out = LG_RUN_DIR "/export.csv";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--uid") == 0 && i + 1 < argc) {
            uid = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--period-ms") == 0 && i + 1 < argc) {
            period = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else {
            fprintf(stderr, "usage: lg_plugin_csv [--uid N] [--period-ms N] [--out FILE]\n");
            return 2;
        }
    }
    if (period < 100) {
        period = 100;
    }
    signal(SIGPIPE, SIG_IGN);
    if (lg_ensure_run_dir() != 0) {
        lg_log(WHO, "cannot use %s: %s", LG_RUN_DIR, strerror(errno));
        return 1;
    }
    FILE *f = fopen(out, "a");
    if (f == NULL) {
        lg_log(WHO, "cannot open %s: %s", out, strerror(errno));
        return 1;
    }
    setvbuf(f, NULL, _IOLBF, 0);
    if (lg_drop_privileges((uid_t)uid, (gid_t)uid, WHO) != 0) {
        return 1;
    }
    if (ftell(f) == 0) {
        fprintf(f, "time,temperature_c,setpoint_c,actuator_running,alarm_state\n");
    }
    lg_log(WHO, "exporting every %d ms to %s", period, out);
    for (;;) {
        lg_request req;
        lg_reply rep;
        memset(&req, 0, sizeof req);
        req.type = LG_REQ_STATUS;
        snprintf(req.origin, sizeof req.origin, "plugin/csv-export");
        memset(&rep, 0, sizeof rep);
        if (lg_ipc_call(LG_IPC_NAME, &req, sizeof req, &rep, sizeof rep) == 0) {
            if (rep.result == LG_RESULT_DENIED) {
                lg_log(WHO, "the guard refuses this plugin (%s): exiting", rep.reason);
                return 3;
            }
            char ts[32], t[16], sp[16];
            lg_timestamp(ts, sizeof ts);
            lg_fmt_c10(t, sizeof t, rep.status.temperature_x10);
            lg_fmt_c10(sp, sizeof sp, rep.status.device_setpoint_x10);
            fprintf(f, "%s,%s,%s,%u,%u\n", ts, t, sp, rep.status.compressor_running,
                    rep.status.alarm_state);
        }
        lg_sleep_ms((unsigned)period);
    }
}
