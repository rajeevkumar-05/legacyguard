#include "envelope.h"

#include "../common/lg_common.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void lg_envelope_defaults(lg_envelope *e)
{
    memset(e, 0, sizeof *e);
    snprintf(e->profile, sizeof e->profile, "fresh-frozen-plasma");
    e->sp_min_x10 = -400;        /* -40.0 degC                           */
    e->sp_max_x10 = -250;        /* -25.0 degC: FFP core-temp requirement */
    e->max_step_x10 = 50;        /* 5.0 degC per command                  */
    e->min_interval_ms = 5000;   /* demo value; a real site would use minutes */
    e->allow_remote_off = 0;
    e->alarm_x10 = -250;         /* alarm when warmer than -25.0 degC     */
    e->warning_x10 = -270;       /* warn when warmer than -27.0 degC      */
    e->alarm_delay_ms = 2000;
    e->poll_period_ms = 250;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) {
        s++;
    }
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) {
        *--end = '\0';
    }
    return s;
}

static int set_c10(int *dst, const char *v)
{
    int x;
    if (lg_parse_c10(v, &x) != 0) {
        return -1;
    }
    *dst = x;
    return 0;
}

static int set_u32(uint32_t *dst, const char *v)
{
    char *end = NULL;
    unsigned long x = strtoul(v, &end, 10);
    if (end == v || *end != '\0' || x > 86400000ul) {
        return -1;
    }
    *dst = (uint32_t)x;
    return 0;
}

int lg_envelope_load(lg_envelope *e, const char *path)
{
    FILE *f = fopen(path, "r");
    if (f == NULL) {
        return -1;
    }
    char line[256];
    int lineno = 0, bad = 0;
    while (fgets(line, sizeof line, f) != NULL && bad == 0) {
        lineno++;
        char *s = trim(line);
        if (*s == '\0' || *s == '#') {
            continue;
        }
        char *eq = strchr(s, '=');
        if (eq == NULL) {
            bad = lineno;
            break;
        }
        *eq = '\0';
        char *k = trim(s), *v = trim(eq + 1);
        int rc = 0;
        if (strcmp(k, "profile") == 0) {
            snprintf(e->profile, sizeof e->profile, "%s", v);
        } else if (strcmp(k, "setpoint_min_c") == 0) {
            rc = set_c10(&e->sp_min_x10, v);
        } else if (strcmp(k, "setpoint_max_c") == 0) {
            rc = set_c10(&e->sp_max_x10, v);
        } else if (strcmp(k, "max_step_c") == 0) {
            rc = set_c10(&e->max_step_x10, v);
        } else if (strcmp(k, "min_interval_ms") == 0) {
            rc = set_u32(&e->min_interval_ms, v);
        } else if (strcmp(k, "allow_remote_compressor_off") == 0) {
            e->allow_remote_off = (strcmp(v, "1") == 0 || strcmp(v, "yes") == 0);
        } else if (strcmp(k, "alarm_c") == 0) {
            rc = set_c10(&e->alarm_x10, v);
        } else if (strcmp(k, "warning_c") == 0) {
            rc = set_c10(&e->warning_x10, v);
        } else if (strcmp(k, "alarm_delay_ms") == 0) {
            rc = set_u32(&e->alarm_delay_ms, v);
        } else if (strcmp(k, "poll_period_ms") == 0) {
            rc = set_u32(&e->poll_period_ms, v);
        } else {
            rc = -1; /* unknown keys are errors: a typo must not silently weaken safety */
        }
        if (rc != 0) {
            bad = lineno;
        }
    }
    fclose(f);
    if (bad == 0 && (e->sp_min_x10 > e->sp_max_x10 || e->max_step_x10 <= 0 ||
                     e->poll_period_ms < 10)) {
        bad = lineno > 0 ? lineno : 1;
    }
    return bad;
}

int lg_env_in_range(const lg_envelope *e, int sp)
{
    return sp >= e->sp_min_x10 && sp <= e->sp_max_x10;
}

int lg_env_check_setpoint(const lg_envelope *e, const lg_env_state *st,
                          int req, uint64_t now_ms, char *reason, size_t n)
{
    char a[16], b[16], c[16];
    if (!lg_env_in_range(e, req)) {
        lg_fmt_c10(a, sizeof a, req);
        lg_fmt_c10(b, sizeof b, e->sp_min_x10);
        lg_fmt_c10(c, sizeof c, e->sp_max_x10);
        snprintf(reason, n, "setpoint %s C is outside the safe range [%s, %s] C for profile '%s'",
                 a, b, c, e->profile);
        return 0;
    }
    int step = req - st->approved_sp_x10;
    if (step < 0) {
        step = -step;
    }
    if (step > e->max_step_x10) {
        lg_fmt_c10(a, sizeof a, step);
        lg_fmt_c10(b, sizeof b, e->max_step_x10);
        snprintf(reason, n, "change of %s C in one command exceeds the maximum step of %s C",
                 a, b);
        return 0;
    }
    if (st->last_change_ms != 0 && now_ms - st->last_change_ms < e->min_interval_ms) {
        snprintf(reason, n, "too soon: changes must be at least %u ms apart",
                 (unsigned)e->min_interval_ms);
        return 0;
    }
    snprintf(reason, n, "within envelope");
    return 1;
}

int lg_env_check_compressor(const lg_envelope *e, int on, char *reason, size_t n)
{
    if (!on && !e->allow_remote_off) {
        snprintf(reason, n, "switching the compressor off remotely is not allowed for profile '%s'",
                 e->profile);
        return 0;
    }
    snprintf(reason, n, "within envelope");
    return 1;
}
