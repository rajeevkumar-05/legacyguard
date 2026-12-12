/*
 * lg_panel - the on-site panel (simulated).
 *
 * In a real installation this is a button and a small display on the guard box,
 * next to the device. It is a separate QNX process with its own uid (1004) and
 * the access level "local" in config/access.conf, and it never touches the
 * network. Changes into the confirmation zone (e.g. a plasma freezer set warmer
 * than -28 C) are held by lg_guard until this panel confirms them, so stolen
 * remote credentials alone cannot move the device close to its limit.
 *
 *   lg_panel status     show what, if anything, is waiting
 *   lg_panel confirm    apply the waiting change (checked against physics again)
 *   lg_panel cancel     discard it
 */
#define _GNU_SOURCE
#include "../common/lg_common.h"
#include "../common/lg_ipc.h"
#include "../common/lg_protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WHO "panel"
#define LG_PANEL_UID 1004

static int call(uint16_t type, lg_reply *rep)
{
    lg_request req;
    memset(&req, 0, sizeof req);
    req.type = type;
    snprintf(req.origin, sizeof req.origin, "on-site panel");
    memset(rep, 0, sizeof *rep);
    return lg_ipc_call(LG_IPC_NAME, &req, sizeof req, rep, sizeof *rep);
}

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "status";
    int uid = LG_PANEL_UID;
    if (argc > 3 && strcmp(argv[2], "--uid") == 0) {
        uid = atoi(argv[3]);
    }
    uint16_t type = strcmp(cmd, "confirm") == 0  ? LG_REQ_LOCAL_CONFIRM
                    : strcmp(cmd, "cancel") == 0 ? LG_REQ_LOCAL_CANCEL
                    : strcmp(cmd, "status") == 0 ? LG_REQ_STATUS
                                                 : 0;
    if (type == 0) {
        fprintf(stderr, "usage: lg_panel status|confirm|cancel [--uid N]\n");
        return 2;
    }
    if (lg_drop_privileges((uid_t)uid, (gid_t)uid, WHO) != 0) {
        return 1;
    }
    lg_reply rep;
    if (call(type, &rep) != 0) {
        printf("guard unreachable\n");
        return 1;
    }
    if (type != LG_REQ_STATUS) {
        printf("%s: %s\n", rep.result == LG_RESULT_OK ? "OK" : rep.result == LG_RESULT_DENIED ? "DENIED" : "REFUSED",
               rep.reason);
        return rep.result == LG_RESULT_OK ? 0 : 1;
    }
    if (rep.result != LG_RESULT_OK) {
        printf("DENIED: %s\n", rep.reason);
        return 1;
    }
    const lg_status *s = &rep.status;
    char t[16], sp[16];
    lg_fmt_c10(t, sizeof t, s->temperature_x10);
    lg_fmt_c10(sp, sizeof sp, s->device_setpoint_x10);
    printf("cabinet %s C, setpoint %s C, remote changes %u of %u in the window\n", t, sp,
           (unsigned)s->budget_used, (unsigned)s->budget_max);
    if (s->pending) {
        char p[16];
        lg_fmt_c10(p, sizeof p, s->pending_sp_x10);
        printf("WAITING: %s asked for %s C, %u s left. Run 'lg_panel confirm' or 'lg_panel cancel'.\n",
               s->pending_by, p, (unsigned)(s->pending_left_ms / 1000u));
    } else {
        printf("nothing is waiting for confirmation\n");
    }
    return 0;
}
