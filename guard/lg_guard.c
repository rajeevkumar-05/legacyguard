/*
 * lg_guard - the LegacyGuard safety guardian.
 *
 * The ONLY process that can open the link to the legacy device. It:
 *   - serves requests from the untrusted agent over QNX message passing,
 *     checking every command against the physical safety envelope;
 *   - polls the device on a high-priority periodic thread, raises local
 *     alarms, and undoes out-of-band setpoint tampering;
 *   - checks every caller's uid (from the QNX kernel) against an access table:
 *     plugins get read-only or request access, unknown callers get nothing;
 *   - writes every decision to an append-only audit log;
 *   - drops to its own uid and locks away all QNX abilities after start-up.
 */
#define _GNU_SOURCE
#include "../common/lg_common.h"
#include "../common/lg_ipc.h"
#include "../common/lg_link.h"
#include "../common/lg_protocol.h"
#include "envelope.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WHO "guard"
#define PRIO_POLL 30   /* periodic device poll + alarm: highest */
#define PRIO_IPC  20   /* request handling (QNX also lends it the client's priority) */
#define IO_TIMEOUT_MS 300

static lg_envelope g_env;
static lg_env_state g_est;
static lg_link g_link;
static lg_status g_st;
static FILE *g_audit;

/* One mutex guards the link and the shared state. QNX mutexes use priority
 * inheritance by default; we also request it explicitly (POSIX) so a
 * low-priority holder can never block the poll thread for long. */
static pthread_mutex_t g_mu;

/* ---- access table (config/access.conf) ---- */
typedef struct {
    int uid;
    int level;           /* LG_ACCESS_* */
    char name[24];
    uint32_t calls, denied;
    uint64_t last_seen_ms;
    uint64_t last_deny_audit_ms[LG_REQ_TYPES]; /* per request type (index type - LG_MSG_BASE; 0 = other) */
} lg_client;
static lg_client g_clients[LG_MAX_CLIENTS];
static int g_nclients;
static uint32_t g_denied_unknown;
static uint64_t g_last_unknown_audit_ms; /* one shared limit for ALL unknown callers */
#define DENY_AUDIT_EVERY_MS 10000 /* a refused caller that keeps retrying must not flood the audit log */

static uint64_t g_over_alarm_since;
static int g_fail_streak;

/* A change that waits for someone at the device to confirm it. */
static struct {
    int active;
    int sp_x10;
    uint64_t since_ms;
    char by[48];
    uint32_t seq;   /* +1 for every new held change: a confirm must name it */
} g_pend;
static uint64_t g_misuse_notice_ms; /* last "possible misuse" notice (rate-limited) */

static void audit(const char *level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void audit(const char *level, const char *fmt, ...)
{
    char ts[32], msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    lg_timestamp(ts, sizeof ts);
    if (g_audit != NULL) {
        fprintf(g_audit, "%s %-7s %s\n", ts, level, msg);
        fflush(g_audit);
    }
    lg_log(WHO, "%-7s %s", level, msg);
}

static void sanitize(char *s, size_t cap)
{
    s[cap - 1] = '\0';
    for (; *s; s++) {
        if (!isprint((unsigned char)*s)) {
            *s = '?';
        }
    }
}

static void set_alarm(int state, const char *text)
{
    if (g_st.alarm_state != state || strcmp(g_st.alarm_text, text) != 0) {
        if (state == LG_ALARM_ACTIVE) {
            audit("ALARM", "%s", text);
            fputc('\a', stderr); /* local, network-independent signal */
        } else if (state == LG_ALARM_WARNING) {
            audit("WARNING", "%s", text);
        } else if (g_st.alarm_state != LG_ALARM_NONE) {
            audit("CLEAR", "alarm condition cleared");
        }
    }
    g_st.alarm_state = (uint8_t)state;
    snprintf(g_st.alarm_text, sizeof g_st.alarm_text, "%s", text);
}

/* A security notice: audited, counted, and shown to plugins and the dashboard. */
static void notice(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void notice(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_st.notice, sizeof g_st.notice, fmt, ap);
    va_end(ap);
    g_st.notice_seq++;
    audit("SECURITY", "%s", g_st.notice);
}

/* a value with the profile's unit: "-32.0 C", "4.5 bar" (callers use 24-byte buffers) */
static void fmt_v(char *buf, size_t n, int x10)
{
    char num[12];
    lg_fmt_c10(num, sizeof num, x10);
    snprintf(buf, n, "%s %s", num, g_env.unit);
}

/* Write an approved setpoint to the device and remember it. Called with g_mu held. */
static int apply_setpoint(int sp, int remote, const char *who)
{
    if (lg_mb_write(&g_link, g_env.modbus_address, g_env.reg_setpoint, (uint16_t)(int16_t)sp,
                    IO_TIMEOUT_MS) != 0) {
        return -1;
    }
    char a[24], b[24];
    fmt_v(a, sizeof a, g_est.approved_sp_x10);
    fmt_v(b, sizeof b, sp);
    uint64_t now = lg_now_ms();
    g_est.approved_sp_x10 = sp;
    g_est.last_change_ms = now;
    if (remote) {
        lg_env_record_change(&g_env, &g_est, now);
    }
    g_st.device_setpoint_x10 = (int16_t)sp;
    g_st.accepted++;
    g_st.change_seq++;
    snprintf(g_st.last_change, sizeof g_st.last_change, "setpoint %.20s -> %.20s by %.38s", a, b, who);
    return 0;
}

/* Called with g_mu held. */
static void poll_device(void)
{
    uint16_t r[16];
    uint64_t t0 = lg_now_us();
    int ok = lg_mb_read(&g_link, g_env.modbus_address, g_env.reg_first, g_env.reg_count, r,
                        IO_TIMEOUT_MS) == 0;
    g_st.last_poll_us = (uint32_t)(lg_now_us() - t0);
    char a[24], b[24];

    if (!ok) {
        g_st.device_online = 0;
        if (++g_fail_streak == 3) {
            set_alarm(LG_ALARM_ACTIVE, "device link lost: no response from legacy controller");
        }
        return;
    }
    if (g_fail_streak >= 3) {
        audit("INFO", "device link restored");
    }
    g_fail_streak = 0;
    g_st.device_online = 1;
    g_st.polls++;
    const uint16_t f = g_env.reg_first;
    g_st.device_setpoint_x10 = (int16_t)r[g_env.reg_setpoint - f];
    g_st.compressor_enable = (uint8_t)r[g_env.reg_actuator - f];
    g_st.temperature_x10 = (int16_t)r[g_env.reg_measure - f];
    g_st.compressor_running = (uint8_t)r[g_env.reg_running - f];

    /* Out-of-band changes (local panel, or someone reaching the link another way). */
    int dev_sp = g_st.device_setpoint_x10;
    if (dev_sp != g_est.approved_sp_x10) {
        fmt_v(a, sizeof a, dev_sp);
        fmt_v(b, sizeof b, g_est.approved_sp_x10);
        if (lg_env_in_range(&g_env, dev_sp) && !lg_env_needs_confirm(&g_env, dev_sp)) {
            audit("LOCAL", "setpoint changed outside LegacyGuard to %s (inside envelope): adopted", a);
            g_est.approved_sp_x10 = dev_sp;
        } else if (lg_mb_write(&g_link, g_env.modbus_address, g_env.reg_setpoint,
                               (uint16_t)(int16_t)g_est.approved_sp_x10, IO_TIMEOUT_MS) == 0) {
            g_st.tamper_restores++;
            g_st.device_setpoint_x10 = (int16_t)g_est.approved_sp_x10;
            audit("TAMPER", "device %s was changed to %s behind the guard: restored to %s",
                  g_env.setpoint_name, a, b);
        } else {
            audit("TAMPER", "device %s is %s and could NOT be restored", g_env.setpoint_name, a);
            set_alarm(LG_ALARM_ACTIVE, "tampering detected and restore failed");
        }
    }
    if (!g_st.compressor_enable && !g_env.allow_remote_off) {
        if (lg_mb_write(&g_link, g_env.modbus_address, g_env.reg_actuator, 1, IO_TIMEOUT_MS) == 0) {
            g_st.tamper_restores++;
            g_st.compressor_enable = 1;
            audit("TAMPER", "%s was disabled behind the guard: re-enabled", g_env.actuator_name);
        }
    }

    /* An unconfirmed change expires: nothing was applied, so nothing to undo. */
    if (g_pend.active && lg_now_ms() - g_pend.since_ms >= g_env.confirm_timeout_ms) {
        fmt_v(b, sizeof b, g_pend.sp_x10);
        g_pend.active = 0;
        notice("change to %s requested by %s was not confirmed on site in time: discarded", b,
               g_pend.by);
    }

    /* Temperature alarm, independent of the network and of the device's own logic. */
    int t = g_st.temperature_x10;
    fmt_v(a, sizeof a, t);
    uint64_t now = lg_now_ms();
    int too_low = g_env.low_alarm_enabled && t < g_env.alarm_low_x10;
    if (t > g_env.alarm_x10 || too_low) {
        if (g_over_alarm_since == 0) {
            g_over_alarm_since = now;
        }
        if (now - g_over_alarm_since >= g_env.alarm_delay_ms) {
            char txt[96];
            snprintf(txt, sizeof txt, "%s %s is %s the alarm limit", g_env.measure_name, a,
                     too_low ? "below" : "above");
            if (g_st.alarm_state != LG_ALARM_ACTIVE) {
                set_alarm(LG_ALARM_ACTIVE, txt);
            }
        }
    } else {
        g_over_alarm_since = 0;
        if (g_st.alarm_state != LG_ALARM_ACTIVE) { /* active alarms latch until acked */
            if (t > g_env.warning_x10 ||
                (g_env.low_alarm_enabled && t < g_env.warning_low_x10)) {
                char txt[96];
                snprintf(txt, sizeof txt, "%s %s is approaching the limit", g_env.measure_name, a);
                if (g_st.alarm_state != LG_ALARM_WARNING) {
                    set_alarm(LG_ALARM_WARNING, txt);
                }
            } else if (g_st.alarm_state != LG_ALARM_NONE) {
                set_alarm(LG_ALARM_NONE, "");
            }
        }
    }
}

static void *poll_thread(void *arg)
{
    (void)arg;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    const long period_ns = (long)g_env.poll_period_ms * 1000000L;
    for (;;) {
        next.tv_nsec += period_ns;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR) {
        }
        /* how late did we wake up? */
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long long late_us = ((long long)(now.tv_sec - next.tv_sec) * 1000000000LL +
                             (now.tv_nsec - next.tv_nsec)) / 1000LL;
        pthread_mutex_lock(&g_mu);
        if (late_us > (long long)g_st.max_jitter_us && g_st.polls > 4) {
            g_st.max_jitter_us = (uint32_t)late_us;
        }
        poll_device();
        pthread_mutex_unlock(&g_mu);
    }
    return NULL;
}

/*
 * Access file format, one client per line:   <uid> <read|request> <name>
 * '#' starts a comment. Any malformed line is an error: like the envelope,
 * a typo must never silently grant access.
 */
static int load_access(const char *path)
{
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return -1;
    }
    char line[256];
    int ln = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        ln++;
        char *h = strchr(line, '#');
        if (h != NULL) {
            *h = '\0';
        }
        char lvl[16], name[64];
        int uid;
        char extra;
        int n = sscanf(line, "%d %15s %63s %c", &uid, lvl, name, &extra);
        if (n <= 0) {
            continue; /* blank or comment-only line */
        }
        if (n != 3 || uid < 0 || g_nclients == LG_MAX_CLIENTS) {
            fclose(f);
            return ln;
        }
        int level = strcmp(lvl, "read") == 0      ? LG_ACCESS_READ
                    : strcmp(lvl, "request") == 0 ? LG_ACCESS_REQUEST
                    : strcmp(lvl, "local") == 0   ? LG_ACCESS_LOCAL
                                                  : -1;
        if (level < 0) {
            fclose(f);
            return ln;
        }
        for (int i = 0; i < g_nclients; i++) {
            if (g_clients[i].uid == uid) { /* duplicate uid: ambiguous, refuse */
                fclose(f);
                return ln;
            }
        }
        lg_client *c = &g_clients[g_nclients++];
        memset(c, 0, sizeof *c);
        c->uid = uid;
        c->level = level;
        snprintf(c->name, sizeof c->name, "%.23s", name);
    }
    fclose(f);
    return 0;
}

static lg_client *find_client(int uid)
{
    for (int i = 0; i < g_nclients; i++) {
        if (g_clients[i].uid == uid) {
            return &g_clients[i];
        }
    }
    return NULL;
}

static const char *level_name(int level)
{
    return level == LG_ACCESS_LOCAL     ? "on-site"
           : level == LG_ACCESS_REQUEST ? "request"
           : level == LG_ACCESS_READ    ? "read-only"
                                        : "no";
}

static int needed_level(uint16_t type)
{
    if (type == LG_REQ_STATUS) {
        return LG_ACCESS_READ;
    }
    if (type == LG_REQ_LOCAL_CONFIRM || type == LG_REQ_LOCAL_CANCEL) {
        return LG_ACCESS_LOCAL;
    }
    return LG_ACCESS_REQUEST;
}

static const char *req_name(uint16_t type)
{
    switch (type) {
    case LG_REQ_STATUS: return "status";
    case LG_REQ_SET_SETPOINT: return "set setpoint";
    case LG_REQ_SET_COMPRESSOR: return "switch actuator";
    case LG_REQ_ACK_ALARM: return "acknowledge alarm";
    case LG_REQ_LOCAL_CONFIRM: return "confirm on site";
    case LG_REQ_LOCAL_CANCEL: return "cancel on site";
    default: return "unknown request";
    }
}

static void fill_status(lg_reply *rep)
{
    g_st.approved_setpoint_x10 = (int16_t)g_est.approved_sp_x10;
    g_st.poll_period_ms = g_env.poll_period_ms;
    g_st.env_min_x10 = (int16_t)g_env.sp_min_x10;
    g_st.env_max_x10 = (int16_t)g_env.sp_max_x10;
    g_st.env_step_x10 = (int16_t)g_env.max_step_x10;
    g_st.env_alarm_x10 = (int16_t)g_env.alarm_x10;
    uint64_t now = lg_now_ms();
    g_st.client_count = (uint32_t)g_nclients;
    for (int i = 0; i < g_nclients; i++) {
        lg_client *c = &g_clients[i];
        g_st.clients[i].uid = (uint32_t)c->uid;
        g_st.clients[i].level = (uint8_t)c->level;
        snprintf(g_st.clients[i].name, sizeof g_st.clients[i].name, "%s", c->name);
        g_st.clients[i].calls = c->calls;
        g_st.clients[i].denied = c->denied;
        uint64_t ago = c->last_seen_ms ? now - c->last_seen_ms : 0xFFFFFFFFu;
        g_st.clients[i].last_seen_ms_ago = ago > 0xFFFFFFFEu ? 0xFFFFFFFFu : (uint32_t)ago;
    }
    g_st.denied_unknown = g_denied_unknown;
    g_st.budget_max = (uint8_t)g_env.change_budget;
    g_st.budget_used = (uint8_t)lg_env_changes_in_window(&g_env, &g_est, now);
    g_st.confirm_enabled = (uint8_t)g_env.confirm_enabled;
    g_st.confirm_above_x10 = (int16_t)g_env.confirm_above_x10;
    snprintf(g_st.device_name, sizeof g_st.device_name, "%s", g_env.device_name);
    snprintf(g_st.setpoint_name, sizeof g_st.setpoint_name, "%s", g_env.setpoint_name);
    snprintf(g_st.actuator_name, sizeof g_st.actuator_name, "%s", g_env.actuator_name);
    snprintf(g_st.measure_name, sizeof g_st.measure_name, "%s", g_env.measure_name);
    snprintf(g_st.unit, sizeof g_st.unit, "%s", g_env.unit);
    g_st.low_alarm_enabled = (uint8_t)g_env.low_alarm_enabled;
    g_st.env_alarm_low_x10 = (int16_t)g_env.alarm_low_x10;
    g_st.pending = (uint8_t)g_pend.active;
    g_st.pending_sp_x10 = (int16_t)(g_pend.active ? g_pend.sp_x10 : 0);
    if (g_pend.active) {
        uint64_t age = now - g_pend.since_ms;
        g_st.pending_left_ms = age >= g_env.confirm_timeout_ms ? 0 : (uint32_t)(g_env.confirm_timeout_ms - age);
        g_st.pending_seq = g_pend.seq;
        snprintf(g_st.pending_by, sizeof g_st.pending_by, "%s", g_pend.by);
    } else {
        g_st.pending_left_ms = 0;
        g_st.pending_by[0] = '\0';
    }
    rep->status = g_st;
}

static void handle(const lg_request *req, lg_reply *rep, int client_uid)
{
    char claimed[sizeof req->origin];
    memcpy(claimed, req->origin, sizeof claimed);
    sanitize(claimed, sizeof claimed);
    char v[24];

    memset(rep, 0, sizeof *rep);
    rep->result = LG_RESULT_OK;

    pthread_mutex_lock(&g_mu);

    /* Identity comes from the kernel (client_uid); the "origin" text in the
     * message is only the client's own description and is logged as such. */
    lg_client *cl = find_client(client_uid);
    char origin[96];
    if (cl != NULL) {
        snprintf(origin, sizeof origin, "%s (uid %d, %s)", cl->name, client_uid, claimed);
        cl->calls++;
        cl->last_seen_ms = lg_now_ms();
    } else {
        snprintf(origin, sizeof origin, "unknown caller (uid %d, %s)", client_uid, claimed);
    }
    int need = needed_level(req->type);
    if (cl == NULL || cl->level < need) {
        rep->result = LG_RESULT_DENIED;
        if (cl == NULL) {
            g_denied_unknown++;
            snprintf(rep->reason, sizeof rep->reason,
                     "uid %d is not in the access table: request refused", client_uid);
        } else {
            cl->denied++;
            snprintf(rep->reason, sizeof rep->reason,
                     "'%s' (uid %d) has %s access: '%s' needs %s access", cl->name,
                     client_uid, level_name(cl->level), req_name(req->type), level_name(need));
        }
        /* Every refusal is counted (shown on the dashboard). The audit log gets
         * at most one line every 10 s per (known client, request type), and one
         * every 10 s for all unknown callers together, so refused callers that
         * keep retrying (even several uids taking turns) cannot flood it. */
        uint64_t now = lg_now_ms();
        unsigned t = (unsigned)(req->type - LG_MSG_BASE);
        uint64_t *last = cl != NULL ? &cl->last_deny_audit_ms[t < LG_REQ_TYPES ? t : 0]
                                    : &g_last_unknown_audit_ms;
        if (*last == 0 || now - *last >= DENY_AUDIT_EVERY_MS) {
            audit("DENY", "%s by %s: %s", req_name(req->type), origin, rep->reason);
            *last = now;
        }
        /* Status only for callers allowed to read it: an unknown caller gets
         * the refusal and nothing else. */
        if (cl != NULL && cl->level >= LG_ACCESS_READ) {
            fill_status(rep);
        }
        pthread_mutex_unlock(&g_mu);
        return;
    }

    switch (req->type) {
    case LG_REQ_STATUS:
        snprintf(rep->reason, sizeof rep->reason, "ok");
        break;

    case LG_REQ_SET_SETPOINT: {
        int sp = req->value;
        int remote = cl->level < LG_ACCESS_LOCAL; /* the on-site panel is not "remote" */
        uint64_t now = lg_now_ms();
        fmt_v(v, sizeof v, sp);
        /* 1. physics: is this change safe at all? (applies to everyone) */
        if (!lg_env_check_setpoint(&g_env, &g_est, sp, now, rep->reason, sizeof rep->reason)) {
            rep->result = LG_RESULT_REJECTED;
            g_st.rejected++;
            audit("REJECT", "setpoint %s requested by %s: %s", v, origin, rep->reason);
            break;
        }
        /* 2. budget: valid credentials making "safe" change after "safe" change */
        if (remote && !lg_env_check_budget(&g_env, &g_est, now, rep->reason, sizeof rep->reason)) {
            rep->result = LG_RESULT_REJECTED;
            g_st.rejected++;
            audit("REJECT", "setpoint %s requested by %s: %s", v, origin, rep->reason);
            /* tell people once a minute at most: every refusal is still audited above */
            if (g_misuse_notice_ms == 0 || now - g_misuse_notice_ms >= 60000u) {
                notice("possible misuse of valid credentials: %s keeps changing the setpoint "
                       "(budget of %u remote changes used up)", cl->name, (unsigned)g_env.change_budget);
                g_misuse_notice_ms = now;
            }
            break;
        }
        /* 3. near the limit: a remote request alone is not enough, someone must be there.
         *    Only one held change at a time: a waiting change cannot be swapped for another
         *    one after the person on site has looked at it. */
        if (remote && g_pend.active) {
            char p[24];
            fmt_v(p, sizeof p, g_pend.sp_x10);
            rep->result = LG_RESULT_REJECTED;
            g_st.rejected++;
            snprintf(rep->reason, sizeof rep->reason,
                     "a change to %s is already waiting for on-site confirmation: "
                     "it must be confirmed, cancelled or expire first", p);
            audit("REJECT", "setpoint %s requested by %s: %s", v, origin, rep->reason);
            break;
        }
        if (remote && lg_env_needs_confirm(&g_env, sp)) {
            char lim[24];
            fmt_v(lim, sizeof lim, g_env.confirm_above_x10);
            g_pend.active = 1;
            g_pend.sp_x10 = sp;
            g_pend.since_ms = now;
            g_pend.seq++;
            snprintf(g_pend.by, sizeof g_pend.by, "%s (uid %d)", cl->name, client_uid);
            rep->result = LG_RESULT_PENDING;
            snprintf(rep->reason, sizeof rep->reason,
                     "%s is above %s: held until someone at the device confirms it "
                     "(within %u s); nothing has been changed",
                     v, lim, (unsigned)(g_env.confirm_timeout_ms / 1000u));
            notice("on-site confirmation needed: %s asked for %s", g_pend.by, v);
            break;
        }
        char who[64];
        snprintf(who, sizeof who, "%s (uid %d)", cl->name, client_uid);
        if (apply_setpoint(sp, remote, who) != 0) {
            rep->result = LG_RESULT_DEVICE;
            snprintf(rep->reason, sizeof rep->reason, "device did not acknowledge the write");
            audit("ERROR", "setpoint %s requested by %s: device write failed", v, origin);
        } else {
            audit("ACCEPT", "setpoint %s requested by %s", v, origin);
        }
        break;
    }

    case LG_REQ_LOCAL_CONFIRM:
    case LG_REQ_LOCAL_CANCEL: {
        if (!g_pend.active) {
            rep->result = LG_RESULT_REJECTED;
            snprintf(rep->reason, sizeof rep->reason, "nothing is waiting for confirmation");
            break;
        }
        fmt_v(v, sizeof v, g_pend.sp_x10);
        if (req->type == LG_REQ_LOCAL_CANCEL) {
            g_pend.active = 0;
            snprintf(rep->reason, sizeof rep->reason, "change to %s cancelled on site", v);
            audit("CANCEL", "change to %s requested by %s was cancelled on site by %s", v,
                  g_pend.by, origin);
            break;
        }
        /* the person on site approved what the panel showed them: the same value and
         * the same request number, or nothing happens */
        if (req->value != g_pend.sp_x10 || req->reserved != (uint16_t)g_pend.seq) {
            char shown[24];
            fmt_v(shown, sizeof shown, req->value);
            rep->result = LG_RESULT_REJECTED;
            snprintf(rep->reason, sizeof rep->reason,
                     "the waiting change is not the one confirmed (%s, request #%u): "
                     "check 'lg_panel status' and confirm again", shown, (unsigned)req->reserved);
            audit("REJECT", "on-site confirm of %s #%u by %s does not match the waiting change (%s #%u)",
                  shown, (unsigned)req->reserved, origin, v, (unsigned)(uint16_t)g_pend.seq);
            break;
        }
        /* the world may have moved on: check physics again before applying */
        if (!lg_env_check_setpoint(&g_env, &g_est, g_pend.sp_x10, lg_now_ms(), rep->reason,
                                   sizeof rep->reason)) {
            rep->result = LG_RESULT_REJECTED;
            break; /* still pending: the panel can try again or cancel */
        }
        char who[96];
        snprintf(who, sizeof who, "%s, confirmed on site", g_pend.by);
        if (apply_setpoint(g_pend.sp_x10, 1, who) != 0) {
            rep->result = LG_RESULT_DEVICE;
            snprintf(rep->reason, sizeof rep->reason, "device did not acknowledge the write");
            break;
        }
        snprintf(rep->reason, sizeof rep->reason, "setpoint %s confirmed on site and applied", v);
        audit("CONFIRM", "setpoint %s requested by %s, confirmed on site by %s", v, g_pend.by, origin);
        g_pend.active = 0;
        break;
    }

    case LG_REQ_SET_COMPRESSOR: {
        int on = req->value != 0;
        if (!lg_env_check_compressor(&g_env, on, rep->reason, sizeof rep->reason)) {
            rep->result = LG_RESULT_REJECTED;
            g_st.rejected++;
            audit("REJECT", "%s %s requested by %s: %s", g_env.actuator_name, on ? "ON" : "OFF",
                  origin, rep->reason);
        } else if (on == g_st.compressor_enable) {
            snprintf(rep->reason, sizeof rep->reason, "%s already %s: nothing to change",
                     g_env.actuator_name, on ? "on" : "off");
        } else if (cl->level < LG_ACCESS_LOCAL &&
                   !lg_env_check_budget(&g_env, &g_est, lg_now_ms(), rep->reason, sizeof rep->reason)) {
            rep->result = LG_RESULT_REJECTED;
            g_st.rejected++;
            audit("REJECT", "%s %s requested by %s: %s", g_env.actuator_name, on ? "ON" : "OFF",
                  origin, rep->reason);
        } else if (lg_mb_write(&g_link, g_env.modbus_address, g_env.reg_actuator, (uint16_t)on,
                               IO_TIMEOUT_MS) != 0) {
            rep->result = LG_RESULT_DEVICE;
            snprintf(rep->reason, sizeof rep->reason, "device did not acknowledge the write");
        } else {
            if (cl->level < LG_ACCESS_LOCAL) {
                lg_env_record_change(&g_env, &g_est, lg_now_ms());
            }
            g_st.accepted++;
            g_st.change_seq++;
            snprintf(g_st.last_change, sizeof g_st.last_change, "%.20s %s by %.24s (uid %d)",
                     g_env.actuator_name, on ? "ON" : "OFF", cl->name, client_uid);
            g_st.compressor_enable = (uint8_t)on;
            audit("ACCEPT", "%s %s requested by %s", g_env.actuator_name, on ? "ON" : "OFF", origin);
        }
        break;
    }

    case LG_REQ_ACK_ALARM:
        if (g_st.alarm_state == LG_ALARM_ACTIVE &&
            (g_st.temperature_x10 > g_env.alarm_x10 ||
             (g_env.low_alarm_enabled && g_st.temperature_x10 < g_env.alarm_low_x10))) {
            rep->result = LG_RESULT_REJECTED;
            snprintf(rep->reason, sizeof rep->reason,
                     "alarm condition still present: cannot acknowledge yet");
        } else {
            if (g_st.alarm_state != LG_ALARM_NONE) {
                audit("ACK", "alarm acknowledged by %s", origin);
            }
            g_st.alarm_state = LG_ALARM_NONE;
            g_st.alarm_text[0] = '\0';
            snprintf(rep->reason, sizeof rep->reason, "acknowledged");
        }
        break;

    default:
        rep->result = LG_RESULT_BADREQ;
        snprintf(rep->reason, sizeof rep->reason, "unknown request type 0x%x", req->type);
        break;
    }
    fill_status(rep);
    pthread_mutex_unlock(&g_mu);
}

static void usage(void)
{
    fprintf(stderr,
            "usage: lg_guard --access FILE [--link SPEC] [--envelope FILE] [--uid N] [--no-drop]\n"
            "  --access FILE    who may talk to the guard: lines of '<uid> <read|request> <name>'\n"
            "  --link SPEC      device link, default " LG_DEFAULT_LINK "\n"
            "  --envelope FILE  safety envelope (key = value), default: built-in plasma profile\n"
            "  --uid N          uid to run as after start-up, default %d\n"
            "  --no-drop        keep current privileges (testing only)\n",
            LG_GUARD_UID);
}

int main(int argc, char **argv)
{
    const char *link_spec = LG_DEFAULT_LINK, *env_path = NULL, *access_path = NULL;
    int uid = LG_GUARD_UID, drop = 1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--link") == 0 && i + 1 < argc) {
            link_spec = argv[++i];
        } else if (strcmp(argv[i], "--envelope") == 0 && i + 1 < argc) {
            env_path = argv[++i];
        } else if (strcmp(argv[i], "--access") == 0 && i + 1 < argc) {
            access_path = argv[++i];
        } else if (strcmp(argv[i], "--uid") == 0 && i + 1 < argc) {
            uid = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--no-drop") == 0) {
            drop = 0;
        } else {
            usage();
            return 2;
        }
    }
    signal(SIGPIPE, SIG_IGN);

    lg_envelope_defaults(&g_env);
    if (env_path != NULL) {
        int rc = lg_envelope_load(&g_env, env_path);
        if (rc != 0) {
            lg_log(WHO, "refusing to start: envelope file %s %s %d", env_path,
                   rc < 0 ? "unreadable" : "has an error on line", rc < 0 ? 0 : rc);
            return 1;
        }
    }

    if (access_path == NULL) {
        lg_log(WHO, "refusing to start: no --access file (who may talk to the guard)");
        usage();
        return 2;
    }
    int arc = load_access(access_path);
    if (arc != 0) {
        lg_log(WHO, "refusing to start: access file %s %s %d", access_path,
               arc < 0 ? "unreadable" : "has an error on line", arc < 0 ? 0 : arc);
        return 1;
    }
    for (int i = 0; i < g_nclients; i++) {
        lg_log(WHO, "access: uid %d '%s' -> %s", g_clients[i].uid, g_clients[i].name,
               level_name(g_clients[i].level));
    }

    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&g_mu, &ma);

    /* ---- privileged start-up: open everything we will ever need ---- */
    if (lg_ensure_run_dir() != 0) {
        lg_log(WHO, "cannot create %s: %s", LG_RUN_DIR, strerror(errno));
        return 1;
    }
    g_audit = fopen(LG_AUDIT_LOG, "a");
    if (g_audit == NULL) {
        lg_log(WHO, "cannot open audit log %s: %s", LG_AUDIT_LOG, strerror(errno));
        return 1;
    }
    int lrc = lg_link_open(&g_link, link_spec);
    if (lrc != 0) {
        lg_log(WHO, "cannot open device link %s: %s", link_spec, strerror(-lrc));
        return 1;
    }

    /* Learn the device's current state, and fix it if it is already unsafe. */
    uint16_t r[16];
    int tries = 0;
    while (lg_mb_read(&g_link, g_env.modbus_address, g_env.reg_first, g_env.reg_count, r,
                      IO_TIMEOUT_MS) != 0) {
        if (++tries == 20) {
            lg_log(WHO, "legacy device does not answer on %s", link_spec);
            return 1;
        }
        lg_sleep_ms(250);
    }
    int sp = (int16_t)r[g_env.reg_setpoint - g_env.reg_first];
    char a[24], b[24];
    fmt_v(a, sizeof a, sp);
    if (lg_env_in_range(&g_env, sp)) {
        g_est.approved_sp_x10 = sp;
    } else {
        int fix = sp < g_env.sp_min_x10 ? g_env.sp_min_x10 : g_env.sp_max_x10;
        fmt_v(b, sizeof b, fix);
        if (lg_mb_write(&g_link, g_env.modbus_address, g_env.reg_setpoint, (uint16_t)(int16_t)fix,
                        IO_TIMEOUT_MS) == 0) {
            audit("TAMPER", "at start-up the device setpoint was %s (unsafe): set to %s", a, b);
            g_est.approved_sp_x10 = fix;
        } else {
            lg_log(WHO, "device setpoint %s is unsafe and cannot be corrected", a);
            return 1;
        }
    }

    lg_ipc_server *srv = lg_ipc_server_create(LG_IPC_NAME);
    if (srv == NULL) {
        lg_log(WHO, "cannot register IPC name '%s': %s", LG_IPC_NAME, strerror(errno));
        return 1;
    }

    /* Real-time priorities are set while we still may; the poll thread gets
     * its priority at creation so it never runs at the wrong one. */
    if (lg_set_thread_priority(PRIO_IPC) != 0) {
        lg_log(WHO, "note: could not set real-time priority (fine on a Linux test build)");
    }
    pthread_attr_t ta;
    pthread_attr_init(&ta);
    struct sched_param sp_param = { .sched_priority = PRIO_POLL };
    pthread_attr_setinheritsched(&ta, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&ta, SCHED_FIFO);
    pthread_attr_setschedparam(&ta, &sp_param);
    pthread_t th;
    if (pthread_create(&th, &ta, poll_thread, NULL) != 0 &&
        pthread_create(&th, NULL, poll_thread, NULL) != 0) { /* Linux without privileges */
        lg_log(WHO, "cannot start poll thread");
        return 1;
    }

    /* ---- from here on: no privileges, ever ---- */
    if (drop && lg_drop_privileges((uid_t)uid, (gid_t)uid, WHO) != 0) {
        lg_log(WHO, "refusing to run with privileges");
        return 1;
    }

    fmt_v(a, sizeof a, g_env.sp_min_x10);
    fmt_v(b, sizeof b, g_env.sp_max_x10);
    audit("START", "LegacyGuard active: profile '%s', setpoint envelope [%s, %s], link %s",
          g_env.profile, a, b, link_spec);

    for (;;) {
        lg_request req;
        size_t len = 0;
        memset(&req, 0, sizeof req);
        int client_uid = -1;
        long long h = lg_ipc_receive(srv, &req, sizeof req, &len, &client_uid);
        if (h < 0) {
            if (errno == EINTR) {
                continue;
            }
            lg_log(WHO, "receive failed: %s", strerror(errno));
            lg_sleep_ms(100);
            continue;
        }
        if (h == 0) {
            continue;
        }
        lg_reply rep;
        if (len < sizeof(uint16_t) * 2 + sizeof(int32_t)) {
            memset(&rep, 0, sizeof rep);
            rep.result = LG_RESULT_BADREQ;
            snprintf(rep.reason, sizeof rep.reason, "malformed request");
        } else {
            handle(&req, &rep, client_uid);
        }
        lg_ipc_reply(srv, h, &rep, sizeof rep);
    }
}
