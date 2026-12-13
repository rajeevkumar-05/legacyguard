/*
 * lg_plugin_alarm - example LegacyGuard plugin: an alarm notifier.
 *
 * A plugin is an ordinary, separate QNX process. It talks to lg_guard over
 * QNX message passing exactly like lg_agent does, and the guard decides what
 * it may do from the plugin's uid (reported by the kernel) and the access
 * table (config/access.conf). This plugin has READ-ONLY access: it watches the
 * guard's status and notifies the on-call team of alarms, of EVERY change made
 * to the device, of security notices (e.g. a change budget used up) and of
 * changes waiting for on-site confirmation, so that a person with valid but
 * stolen credentials cannot change things quietly. It cannot
 * change the device, and if it crashes, the guard and the device carry on
 * (each is its own process; QNX isolates them).
 *
 *   lg_plugin_alarm [--uid N] [--period-ms N] [--out FILE] [--try-write C]
 *
 * --try-write V asks the guard once to set the value V, to show that a
 * read-only plugin is refused.
 * --crash-after-ms N simulates a plugin bug: after N ms the plugin dereferences
 * a NULL pointer (a real SIGSEGV), to show the guard and device are unaffected.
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
#include <unistd.h>

#define WHO "plugin/alarm"
#define LG_PLUGIN_ALARM_UID 1003

static int call(uint16_t type, int32_t value, lg_reply *rep)
{
    lg_request req;
    memset(&req, 0, sizeof req);
    req.type = type;
    req.value = value;
    snprintf(req.origin, sizeof req.origin, "plugin/alarm-notifier");
    memset(rep, 0, sizeof *rep);
    return lg_ipc_call(LG_IPC_NAME, &req, sizeof req, rep, sizeof *rep);
}

static const char *state_name(int s)
{
    return s == LG_ALARM_ACTIVE ? "ALARM" : s == LG_ALARM_WARNING ? "WARNING" : "normal";
}

static void usage(void)
{
    fprintf(stderr,
            "usage: lg_plugin_alarm [--uid N] [--period-ms N] [--out FILE] [--try-write C]\n"
            "  --uid N        uid to run as, default %d (must be in the guard's access table)\n"
            "  --period-ms N  how often to read the guard's status, default 500\n"
            "  --out FILE     where to record notifications, default " LG_RUN_DIR "/alerts.log\n"
            "  --try-write V  once, ask the guard to set V (a read-only plugin is refused)\n"
            "  --crash-after-ms N  demo only: crash with a real SIGSEGV after N ms\n",
            LG_PLUGIN_ALARM_UID);
}

int main(int argc, char **argv)
{
    int uid = LG_PLUGIN_ALARM_UID, period = 500;
    const char *out = LG_RUN_DIR "/alerts.log", *try_write = NULL;
    int crash_after_ms = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--uid") == 0 && i + 1 < argc) {
            uid = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--period-ms") == 0 && i + 1 < argc) {
            period = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if (strcmp(argv[i], "--try-write") == 0 && i + 1 < argc) {
            try_write = argv[++i];
        } else if (strcmp(argv[i], "--crash-after-ms") == 0 && i + 1 < argc) {
            crash_after_ms = atoi(argv[++i]);
        } else {
            usage();
            return 2;
        }
    }
    if (period < 50) {
        period = 50;
    }
    signal(SIGPIPE, SIG_IGN);

    /* Open the only file we will write while we may, then drop everything. */
    if (lg_ensure_run_dir() != 0) {
        lg_log(WHO, "cannot create %s: %s", LG_RUN_DIR, strerror(errno));
        return 1;
    }
    FILE *f = fopen(out, "a");
    if (f == NULL) {
        lg_log(WHO, "cannot open %s: %s", out, strerror(errno));
        return 1;
    }
    setvbuf(f, NULL, _IOLBF, 0);
    if (lg_drop_privileges((uid_t)uid, (gid_t)uid, WHO) != 0) {
        lg_log(WHO, "refusing to run with privileges");
        return 1;
    }

    lg_reply rep;
    if (try_write != NULL) {
        int x10;
        if (lg_parse_c10(try_write, &x10) != 0) {
            lg_log(WHO, "bad --try-write value '%s'", try_write);
            return 2;
        }
        if (call(LG_REQ_SET_SETPOINT, x10, &rep) != 0) {
            lg_log(WHO, "try-write: guard unreachable");
        } else {
            lg_log(WHO, "try-write %s %s -> %s: %s", try_write, rep.status.unit[0] ? rep.status.unit : "C",
                   rep.result == LG_RESULT_DENIED ? "DENIED" : rep.result == LG_RESULT_OK ? "ACCEPTED" : "REFUSED",
                   rep.reason);
        }
    }

    lg_log(WHO, "watching the guard every %d ms, notifications -> %s", period, out);
    int last = -1, guard_up = -1, first = 1;
    uint32_t last_change = 0, last_notice = 0;
    uint64_t started = lg_now_ms();
    for (;;) {
        if (crash_after_ms >= 0 && lg_now_ms() - started >= (uint64_t)crash_after_ms) {
            lg_log(WHO, "simulating a plugin bug: NULL pointer dereference");
            volatile int *volatile bad = NULL;
            *bad = 1; /* SIGSEGV: QNX terminates only this process */
        }
        int ok = call(LG_REQ_STATUS, 0, &rep) == 0 && rep.result == LG_RESULT_OK;
        if (ok != guard_up) {
            char ts[32];
            lg_timestamp(ts, sizeof ts);
            if (rep.result == LG_RESULT_DENIED) {
                fprintf(f, "%s NOTIFY guard refuses this plugin: %s\n", ts, rep.reason);
                lg_log(WHO, "the guard refuses this plugin (%s): exiting", rep.reason);
                return 3;
            } else {
                fprintf(f, "%s NOTIFY guard %s\n", ts, ok ? "reachable" : "UNREACHABLE: device runs on its own thermostat");
            }
            guard_up = ok;
        }
        if (ok && first) { /* don't replay what happened before we started */
            last_change = rep.status.change_seq;
            last_notice = rep.status.notice_seq;
            first = 0;
        }
        /* notices first: a confirmation request comes before the change it led to */
        if (ok && rep.status.notice_seq != last_notice) {
            char ts[32];
            lg_timestamp(ts, sizeof ts);
            fprintf(f, "%s NOTIFY SECURITY: %s\n", ts, rep.status.notice);
            lg_log(WHO, "security notice: %s (on-call notified)", rep.status.notice);
            last_notice = rep.status.notice_seq;
        }
        if (ok && rep.status.change_seq != last_change) {
            char ts[32];
            lg_timestamp(ts, sizeof ts);
            fprintf(f, "%s NOTIFY device changed: %s\n", ts, rep.status.last_change);
            lg_log(WHO, "device changed: %s (on-call notified)", rep.status.last_change);
            last_change = rep.status.change_seq;
        }
        if (ok && rep.status.alarm_state != last) {
            char ts[32], t[16];
            lg_timestamp(ts, sizeof ts);
            lg_fmt_c10(t, sizeof t, rep.status.temperature_x10);
            fprintf(f, "%s NOTIFY %s %s at %s %s%s%s\n", ts, rep.status.device_name,
                    state_name(rep.status.alarm_state), t, rep.status.unit,
                    rep.status.alarm_text[0] ? ": " : "", rep.status.alarm_text);
            lg_log(WHO, "%s %s at %s %s (on-call notified)", rep.status.device_name,
                   state_name(rep.status.alarm_state), t, rep.status.unit);
            last = rep.status.alarm_state;
        }
        lg_sleep_ms((unsigned)period);
    }
}
