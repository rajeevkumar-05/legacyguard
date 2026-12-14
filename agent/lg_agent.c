/*
 * lg_agent - the network-facing remote-monitoring agent. TREATED AS UNTRUSTED.
 *
 * It plays the role of the contractor's remote-monitoring software in the
 * November 2026 incident. It serves the web dashboard and a small JSON API,
 * but it has no authority of its own: every change is a *request* sent to the
 * guard over QNX message passing. After start-up it runs as its own uid with
 * every QNX ability denied and locked, so even a fully compromised agent
 * cannot open the device link or regain privileges.
 *
 * --unsafe-direct SPEC runs it the way legacy sites are wired today (no guard):
 * the agent writes straight to the device. Used only for the "before" demo.
 *
 * The /api/attack/... endpoints exist for the demo: they make the agent behave
 * as if an attacker controlled it.
 */
#define _GNU_SOURCE
#include "../common/lg_common.h"
#include "../common/lg_ipc.h"
#include "../common/lg_link.h"
#include "../common/lg_protocol.h"
#include "../guard/envelope.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <unistd.h>

#define WHO "agent"
#ifdef __QNX__
#define LG_BLOCKED_BY "BLOCKED BY QNX"
#else
#define LG_BLOCKED_BY "BLOCKED BY OS"
#endif
#define PRIO_AGENT 10

static const char *g_web_dir = "web";
static const char *g_direct = NULL; /* --unsafe-direct link spec */
/* The device profile: register addresses (for "no guard" mode and the direct-
 * write attack) and labels. The agent never enforces it: only the guard does. */
static lg_envelope g_prof;
static int g_maint_port = 5020;

/* ---------------- small helpers ---------------- */

typedef struct {
    char *p;
    size_t len, cap;
} sbuf;

static void sb_add(sbuf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void sb_add(sbuf *b, const char *fmt, ...)
{
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        int n = vsnprintf(b->p + b->len, b->cap - b->len, fmt, ap);
        va_end(ap);
        if (n < 0) {
            return;
        }
        if ((size_t)n < b->cap - b->len) {
            b->len += (size_t)n;
            return;
        }
        size_t nc = (b->cap + (size_t)n) * 2 + 256;
        char *np = realloc(b->p, nc);
        if (np == NULL) {
            return;
        }
        b->p = np;
        b->cap = nc;
    }
}

static void send_all(int fd, const char *b, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, b, n);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) {
                continue;
            }
            return;
        }
        b += w;
        n -= (size_t)w;
    }
}

static void respond(int c, int code, const char *type, const char *body, size_t len)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : (code == 404 ? "Not Found" : "Error"), type, len);
    send_all(c, hdr, (size_t)n);
    send_all(c, body, len);
}

static void respond_json(int c, int code, sbuf *b)
{
    respond(c, code, "application/json", b->p ? b->p : "{}", b->p ? b->len : 2);
}

static int query_param(const char *path, const char *key, char *out, size_t n)
{
    const char *q = strchr(path, '?');
    size_t kl = strlen(key);
    while (q != NULL) {
        q++;
        if (strncmp(q, key, kl) == 0 && q[kl] == '=') {
            const char *v = q + kl + 1;
            size_t i = 0;
            while (v[i] != '\0' && v[i] != '&' && i + 1 < n) {
                out[i] = v[i];
                i++;
            }
            out[i] = '\0';
            return 0;
        }
        q = strchr(q, '&');
    }
    return -1;
}

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);
    size_t r;
    while (b != NULL && (r = fread(b + n, 1, cap - n - 1, f)) > 0) {
        n += r;
        if (cap - n < 2) {
            char *nb = realloc(b, cap * 2);
            if (nb == NULL) {
                free(b);
                b = NULL;
                break;
            }
            b = nb;
            cap *= 2;
        }
    }
    fclose(f);
    if (b != NULL) {
        b[n] = '\0';
        *len = n;
    }
    return b;
}

/* ---------------- talking to the guard (or, unsafely, to the device) ---------------- */

static int guard_call(uint16_t type, int32_t value, const char *origin, lg_reply *rep)
{
    lg_request req;
    memset(&req, 0, sizeof req);
    req.type = type;
    req.value = value;
    snprintf(req.origin, sizeof req.origin, "%s", origin);
    memset(rep, 0, sizeof *rep);
    return lg_ipc_call(LG_IPC_NAME, &req, sizeof req, rep, sizeof *rep);
}

static int direct_write(uint16_t reg, uint16_t value, char *err, size_t n)
{
    lg_link l;
    int rc = lg_link_open(&l, g_direct);
    if (rc != 0) {
        snprintf(err, n, "cannot open device link: %s", strerror(-rc));
        return -1;
    }
    rc = lg_mb_write(&l, g_prof.modbus_address, reg, value, 300);
    lg_link_close(&l);
    if (rc != 0) {
        snprintf(err, n, "device did not acknowledge");
        return -1;
    }
    return 0;
}

static void add_guard_json(sbuf *b, const lg_reply *rep)
{
    const lg_status *s = &rep->status;
    char alarm[200];
    lg_json_escape(alarm, sizeof alarm, s->alarm_text);
    sb_add(b,
           "{\"temperature_c\":%.1f,\"device_setpoint_c\":%.1f,\"approved_setpoint_c\":%.1f,"
           "\"compressor_enable\":%u,\"compressor_running\":%u,\"device_online\":%u,"
           "\"alarm_state\":%u,\"alarm_text\":\"%s\",\"accepted\":%u,\"rejected\":%u,"
           "\"tamper_restores\":%u,\"polls\":%u,\"poll_period_ms\":%u,\"max_jitter_us\":%u,"
           "\"last_poll_us\":%u,\"envelope\":{\"min_c\":%.1f,\"max_c\":%.1f,\"step_c\":%.1f,"
           "\"alarm_c\":%.1f},",
           s->temperature_x10 / 10.0, s->device_setpoint_x10 / 10.0,
           s->approved_setpoint_x10 / 10.0, s->compressor_enable, s->compressor_running,
           s->device_online, s->alarm_state, alarm, s->accepted, s->rejected,
           s->tamper_restores, s->polls, s->poll_period_ms, s->max_jitter_us, s->last_poll_us,
           s->env_min_x10 / 10.0, s->env_max_x10 / 10.0, s->env_step_x10 / 10.0,
           s->env_alarm_x10 / 10.0);
    /* clients from the guard's access table (the agent itself and plugins) */
    sb_add(b, "\"denied_unknown\":%u,\"clients\":[", s->denied_unknown);
    uint32_t n = s->client_count > LG_MAX_CLIENTS ? LG_MAX_CLIENTS : s->client_count;
    for (uint32_t i = 0; i < n; i++) {
        char name[64];
        char nm[sizeof s->clients[i].name + 1];
        memcpy(nm, s->clients[i].name, sizeof s->clients[i].name);
        nm[sizeof s->clients[i].name] = '\0';
        lg_json_escape(name, sizeof name, nm);
        long ago = s->clients[i].last_seen_ms_ago == 0xFFFFFFFFu ? -1 : (long)s->clients[i].last_seen_ms_ago;
        sb_add(b, "%s{\"uid\":%u,\"name\":\"%s\",\"access\":\"%s\",\"calls\":%u,"
                  "\"denied\":%u,\"last_seen_ms_ago\":%ld}",
               i ? "," : "", s->clients[i].uid, name,
               s->clients[i].level == LG_ACCESS_LOCAL     ? "on-site"
               : s->clients[i].level == LG_ACCESS_REQUEST ? "request"
                                                          : "read-only",
               s->clients[i].calls, s->clients[i].denied, ago);
    }
    sb_add(b, "],");
    char last[200], note[260], by[100];
    lg_json_escape(last, sizeof last, s->last_change);
    lg_json_escape(note, sizeof note, s->notice);
    lg_json_escape(by, sizeof by, s->pending_by);
    sb_add(b, "\"change_seq\":%u,\"last_change\":\"%s\",\"budget_used\":%u,\"budget_max\":%u,"
              "\"confirm_enabled\":%u,\"confirm_above_c\":%.1f,\"notice_seq\":%u,\"notice\":\"%s\",",
           s->change_seq, last, s->budget_used, s->budget_max, s->confirm_enabled,
           s->confirm_above_x10 / 10.0, s->notice_seq, note);
    if (s->pending) {
        sb_add(b, "\"pending\":{\"setpoint_c\":%.1f,\"by\":\"%s\",\"left_s\":%u}}",
               s->pending_sp_x10 / 10.0, by, (unsigned)(s->pending_left_ms / 1000u));
    } else {
        sb_add(b, "\"pending\":null}");
    }
}

static void add_result_json(sbuf *b, int ok, const char *verdict, const char *reason,
                            const char *path)
{
    char r[400];
    lg_json_escape(r, sizeof r, reason);
    sb_add(b, "{\"ok\":%s,\"verdict\":\"%s\",\"reason\":\"%s\",\"path\":\"%s\"}",
           ok ? "true" : "false", verdict, r, path);
}

/* ---------------- API ---------------- */

/* Append the last max lines of a log file as JSON strings, newest first. */
static void add_lines_json(sbuf *b, const char *path, int max)
{
    size_t n = 0;
    char *log = read_file(path, &n);
    if (log == NULL) {
        return;
    }
    int count = 0;
    char *end = log + n;
    while (end > log && count < max) {
        while (end > log && (end[-1] == '\n')) {
            *--end = '\0';
        }
        char *start = end;
        while (start > log && start[-1] != '\n') {
            start--;
        }
        if (start == end) {
            break;
        }
        char esc[1200];
        lg_json_escape(esc, sizeof esc, start);
        sb_add(b, "%s\"%s\"", count ? "," : "", esc);
        count++;
        end = start;
    }
    free(log);
}

static void api_state(int c)
{
    sbuf b = { 0 };
    struct utsname u;
    char os[200] = "unknown";
    if (uname(&u) == 0) {
        char raw[200];
        snprintf(raw, sizeof raw, "%.60s %.60s %.60s", u.sysname, u.release, u.machine);
        lg_json_escape(os, sizeof os, raw);
    }
    char dn[100], sn[50], an[50], mn[70], low[24] = "null";
    if (g_prof.low_alarm_enabled) {
        snprintf(low, sizeof low, "%.1f", g_prof.alarm_low_x10 / 10.0);
    }
    lg_json_escape(dn, sizeof dn, g_prof.device_name);
    lg_json_escape(sn, sizeof sn, g_prof.setpoint_name);
    lg_json_escape(an, sizeof an, g_prof.actuator_name);
    lg_json_escape(mn, sizeof mn, g_prof.measure_name);
    char un[24];
    lg_json_escape(un, sizeof un, g_prof.unit);
    sb_add(&b, "{\"mode\":\"%s\",\"os\":\"%s\",\"device\":{\"name\":\"%s\",\"setpoint\":\"%s\","
               "\"actuator\":\"%s\",\"measure\":\"%s\",\"unit\":\"%s\",\"min_c\":%.1f,\"max_c\":%.1f,\"step_c\":%.1f,\"alarm_c\":%.1f,"
               "\"alarm_low_c\":%s,\"confirm_above_c\":%.1f,\"confirm\":%d},\"guard\":",
           g_direct ? "unprotected" : "guarded", os, dn, sn, an, mn, un, g_prof.sp_min_x10 / 10.0,
           g_prof.sp_max_x10 / 10.0, g_prof.max_step_x10 / 10.0, g_prof.alarm_x10 / 10.0, low,
           g_prof.confirm_above_x10 / 10.0, g_prof.confirm_enabled);
    lg_reply rep;
    if (!g_direct && guard_call(LG_REQ_STATUS, 0, "agent/status", &rep) == 0 &&
        rep.result == LG_RESULT_OK) {
        add_guard_json(&b, &rep);
    } else {
        sb_add(&b, "null");
    }
    size_t n = 0;
    char *plant = read_file(LG_PLANT_STATE, &n);
    while (plant != NULL && n > 0 && (plant[n - 1] == '\n' || plant[n - 1] == '\r')) {
        plant[--n] = '\0';
    }
    sb_add(&b, ",\"plant\":%s,\"audit\":[", (plant != NULL && n > 0) ? plant : "null");
    free(plant);

    add_lines_json(&b, LG_AUDIT_LOG, 40);
    sb_add(&b, "],\"alerts\":[");
    add_lines_json(&b, LG_RUN_DIR "/alerts.log", 12); /* what the alarm plugin told on-call staff */
    sb_add(&b, "]}");
    respond_json(c, 200, &b);
    free(b.p);
}

static void api_setpoint(int c, const char *path, const char *origin)
{
    sbuf b = { 0 };
    char v[32];
    int x10;
    if (query_param(path, "c", v, sizeof v) != 0 || lg_parse_c10(v, &x10) != 0) {
        add_result_json(&b, 0, "BADREQ", "expected ?c=<degrees C>", "none");
        respond_json(c, 400, &b);
        free(b.p);
        return;
    }
    if (g_direct) {
        char err[160] = "written straight to the device: nothing checked it";
        int ok = direct_write(g_prof.reg_setpoint, (uint16_t)(int16_t)x10, err, sizeof err) == 0;
        add_result_json(&b, ok, ok ? "WRITTEN" : "ERROR", err, "agent -> device (no guard)");
    } else {
        lg_reply rep;
        if (guard_call(LG_REQ_SET_SETPOINT, x10, origin, &rep) != 0) {
            add_result_json(&b, 0, "ERROR", "guard unreachable: no change made (fail-safe)",
                            "agent -> guard");
        } else {
            add_result_json(&b, rep.result == LG_RESULT_OK,
                            rep.result == LG_RESULT_OK ? "ACCEPTED"
                            : rep.result == LG_RESULT_REJECTED ? "REJECTED"
                            : rep.result == LG_RESULT_DENIED ? "DENIED"
                            : rep.result == LG_RESULT_PENDING ? "PENDING" : "ERROR",
                            rep.reason, rep.result == LG_RESULT_PENDING ? "agent -> guard (held: waits for the on-site panel)"
                                        : rep.result == LG_RESULT_OK ? "agent -> guard -> device" : "agent -> guard (stopped)");
        }
    }
    respond_json(c, 200, &b);
    free(b.p);
}

static void api_compressor(int c, const char *path, const char *origin)
{
    sbuf b = { 0 };
    char v[8];
    if (query_param(path, "on", v, sizeof v) != 0 || (strcmp(v, "0") != 0 && strcmp(v, "1") != 0)) {
        add_result_json(&b, 0, "BADREQ", "expected ?on=0 or ?on=1", "none");
        respond_json(c, 400, &b);
        free(b.p);
        return;
    }
    int on = v[0] == '1';
    if (g_direct) {
        char err[160] = "written straight to the device: nothing checked it";
        int ok = direct_write(g_prof.reg_actuator, (uint16_t)on, err, sizeof err) == 0;
        add_result_json(&b, ok, ok ? "WRITTEN" : "ERROR", err, "agent -> device (no guard)");
    } else {
        lg_reply rep;
        if (guard_call(LG_REQ_SET_COMPRESSOR, on, origin, &rep) != 0) {
            add_result_json(&b, 0, "ERROR", "guard unreachable: no change made (fail-safe)",
                            "agent -> guard");
        } else {
            add_result_json(&b, rep.result == LG_RESULT_OK,
                            rep.result == LG_RESULT_OK ? "ACCEPTED"
                            : rep.result == LG_RESULT_REJECTED ? "REJECTED"
                            : rep.result == LG_RESULT_DENIED ? "DENIED"
                            : rep.result == LG_RESULT_PENDING ? "PENDING" : "ERROR",
                            rep.reason, rep.result == LG_RESULT_PENDING ? "agent -> guard (held: waits for the on-site panel)"
                                        : rep.result == LG_RESULT_OK ? "agent -> guard -> device" : "agent -> guard (stopped)");
        }
    }
    respond_json(c, 200, &b);
    free(b.p);
}

static void api_ack(int c, const char *origin)
{
    sbuf b = { 0 };
    lg_reply rep;
    if (g_direct || guard_call(LG_REQ_ACK_ALARM, 0, origin, &rep) != 0) {
        add_result_json(&b, 0, "ERROR", "no guard", "none");
    } else {
        add_result_json(&b, rep.result == LG_RESULT_OK, rep.result == LG_RESULT_OK ? "OK" : "REJECTED",
                        rep.reason, "agent -> guard");
    }
    respond_json(c, 200, &b);
    free(b.p);
}

/*
 * Demo: assume an attacker has taken over this agent process and tries to
 * skip the guard by opening the device link itself.
 */
static void api_attack_direct(int c, const char *path, const char *link_spec)
{
    sbuf b = { 0 };
    char v[32] = "110";
    int x10 = 1100;
    if (query_param(path, "c", v, sizeof v) != 0 || lg_parse_c10(v, &x10) != 0) {
        x10 = 1100;
    }
    lg_link l;
    int rc = lg_link_open(&l, link_spec);
    if (rc != 0) {
        char why[200];
        snprintf(why, sizeof why,
                 "compromised agent (uid %d) tried to open the device link %s directly: %s",
                 (int)getuid(), link_spec, strerror(-rc));
        lg_log(WHO, "ATTACK BLOCKED BY OS: %s", why);
        add_result_json(&b, 0, LG_BLOCKED_BY, why, "agent -X-> device");
    } else {
        int ok = lg_mb_write(&l, g_prof.modbus_address, g_prof.reg_setpoint, (uint16_t)(int16_t)x10, 300) == 0;
        lg_link_close(&l);
        add_result_json(&b, ok, ok ? "WRITTEN" : "ERROR",
                        ok ? "the agent could reach the device directly: nothing stopped it"
                           : "device did not acknowledge",
                        "agent -> device");
    }
    respond_json(c, 200, &b);
    free(b.p);
}

/*
 * Demo: assume the agent is fully compromised and the attacker tries to use it
 * as a stepping stone, opening a new network connection (here: to the legacy
 * device's unauthenticated maintenance port). On QNX the agent has denied and
 * locked all procmgr abilities, so socket() itself is refused by the OS.
 * (The maintenance-port bypass itself is sent from outside the agent: see
 * maintBypass() in web/index.html and scripts/attack-demo.sh.)
 */
static void api_attack_connect(int c)
{
    sbuf b = { 0 };
    const char *verdict = "ERROR";
    int ok = 0;
    char why[240];
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        int e = errno;
        if (e == EPERM || e == EACCES) {
            verdict = "BLOCKED BY QNX";
            ok = 1;
        }
        snprintf(why, sizeof why,
                 "compromised agent (uid %d) tried to open a new network connection: socket() failed: %s",
                 (int)getuid(), strerror(e));
    } else {
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons((uint16_t)g_maint_port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) {
            verdict = "CONNECTED";
            snprintf(why, sizeof why,
                     "compromised agent opened a connection to the maintenance port :%d "
                     "(the OS did not stop it)", g_maint_port);
        } else {
            snprintf(why, sizeof why, "connect() to :%d failed: %s", g_maint_port, strerror(errno));
        }
        close(fd);
    }
    add_result_json(&b, ok, verdict, why, "agent -X-> network");
    respond_json(c, 200, &b);
    free(b.p);
}

static void serve_file(int c, const char *name, const char *type)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_web_dir, name);
    size_t n = 0;
    char *body = read_file(path, &n);
    if (body == NULL) {
        const char *msg = "dashboard file not found (check --web)";
        respond(c, 404, "text/plain", msg, strlen(msg));
        return;
    }
    respond(c, 200, type, body, n);
    free(body);
}

static void handle_client(int c, const char *peer, const char *link_spec)
{
    char buf[8192];
    size_t have = 0;
    uint64_t deadline = lg_now_ms() + 2000;
    while (have < sizeof buf - 1 && lg_now_ms() < deadline) {
        struct pollfd p = { c, POLLIN, 0 };
        if (poll(&p, 1, 200) <= 0) {
            continue;
        }
        ssize_t r = read(c, buf + have, sizeof buf - 1 - have);
        if (r <= 0) {
            break;
        }
        have += (size_t)r;
        buf[have] = '\0';
        if (strstr(buf, "\r\n\r\n") != NULL) {
            break;
        }
    }
    buf[have] = '\0';
    char method[8] = "", path[512] = "";
    if (sscanf(buf, "%7s %511s", method, path) != 2) {
        return;
    }
    char origin[32];
    snprintf(origin, sizeof origin, "agent/http %s", peer);

    int is_post = strcmp(method, "POST") == 0;
    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        serve_file(c, "index.html", "text/html; charset=utf-8");
    } else if (strcmp(path, "/api/state") == 0) {
        api_state(c);
    } else if (is_post && strncmp(path, "/api/setpoint", 13) == 0) {
        api_setpoint(c, path, origin);
    } else if (is_post && strncmp(path, "/api/compressor", 15) == 0) {
        api_compressor(c, path, origin);
    } else if (is_post && strcmp(path, "/api/ack") == 0) {
        api_ack(c, origin);
    } else if (is_post && strncmp(path, "/api/attack/direct", 18) == 0) {
        api_attack_direct(c, path, link_spec);
    } else if (is_post && strncmp(path, "/api/attack/connect", 19) == 0) {
        api_attack_connect(c);
    } else {
        const char *msg = "not found";
        respond(c, 404, "text/plain", msg, strlen(msg));
    }
}

static void usage(void)
{
    fprintf(stderr,
            "usage: lg_agent [--port N] [--web DIR] [--uid N] [--no-drop]\n"
            "                [--link SPEC] [--maint-port N] [--profile FILE] [--unsafe-direct SPEC]\n"
            "  --port N            HTTP port (default 8080)\n"
            "  --web DIR           dashboard directory (default ./web)\n"
            "  --uid N             uid to run as (default %d)\n"
            "  --no-drop           keep current privileges (testing only)\n"
            "  --link SPEC         device link the attack demo will try (default " LG_DEFAULT_LINK ")\n"
            "  --maint-port N      maintenance port the connect demo targets (default 5020)\n"
            "  --profile FILE      device profile (registers and names; enforced only by the guard)\n"
            "  --unsafe-direct SPEC NO GUARD: write to the device directly (\"before\" demo)\n",
            LG_AGENT_UID);
}

int main(int argc, char **argv)
{
    lg_envelope_defaults(&g_prof);
    int port = 8080, uid = LG_AGENT_UID, drop = 1;
    const char *link_spec = LG_DEFAULT_LINK;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--web") == 0 && i + 1 < argc) {
            g_web_dir = argv[++i];
        } else if (strcmp(argv[i], "--uid") == 0 && i + 1 < argc) {
            uid = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--no-drop") == 0) {
            drop = 0;
        } else if (strcmp(argv[i], "--link") == 0 && i + 1 < argc) {
            link_spec = argv[++i];
        } else if (strcmp(argv[i], "--maint-port") == 0 && i + 1 < argc) {
            g_maint_port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--profile") == 0 && i + 1 < argc) {
            const char *pf = argv[++i];
            int prc = lg_envelope_load(&g_prof, pf);
            if (prc != 0) {
                lg_log(WHO, "cannot use profile %s (%s %d)", pf, prc < 0 ? "unreadable" : "error on line",
                       prc < 0 ? 0 : prc);
                return 1;
            }
        } else if (strcmp(argv[i], "--unsafe-direct") == 0 && i + 1 < argc) {
            g_direct = argv[++i];
            link_spec = g_direct;
        } else {
            usage();
            return 2;
        }
    }
    signal(SIGPIPE, SIG_IGN);

    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lfd < 0 || bind(lfd, (struct sockaddr *)&a, sizeof a) != 0 || listen(lfd, 16) != 0) {
        lg_log(WHO, "cannot listen on port %d: %s", port, strerror(errno));
        return 1;
    }
    (void)lg_set_thread_priority(PRIO_AGENT);

    if (g_direct) {
        lg_log(WHO, "WARNING: --unsafe-direct: running WITHOUT LegacyGuard (demo of today's setup)");
    } else if (drop && lg_drop_privileges((uid_t)uid, (gid_t)uid, WHO) != 0) {
        lg_log(WHO, "refusing to run with privileges");
        return 1;
    }
    lg_log(WHO, "dashboard on http://0.0.0.0:%d/ (mode: %s)", port,
           g_direct ? "UNPROTECTED" : "guarded");

    for (;;) {
        struct sockaddr_in peer;
        socklen_t pl = sizeof peer;
        int c = accept(lfd, (struct sockaddr *)&peer, &pl);
        if (c < 0) {
            continue;
        }
        char ip[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
        handle_client(c, ip, link_spec);
        close(c);
    }
}
