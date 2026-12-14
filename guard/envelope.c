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
    snprintf(e->device_name, sizeof e->device_name, "Plasma freezer");
    snprintf(e->setpoint_name, sizeof e->setpoint_name, "setpoint");
    snprintf(e->actuator_name, sizeof e->actuator_name, "compressor");
    snprintf(e->measure_name, sizeof e->measure_name, "cabinet temperature");
    snprintf(e->unit, sizeof e->unit, "C");
    e->reg_setpoint = 0;
    e->reg_actuator = 1;
    e->reg_measure = 2;
    e->reg_running = 3;
    e->reg_first = 0;
    e->reg_count = 4;
    e->modbus_address = 1;       /* LG_MB_SLAVE_ID, what the simulator answers to */
    e->low_alarm_enabled = 0;
    e->sp_min_x10 = -400;        /* -40.0 degC                           */
    e->sp_max_x10 = -250;        /* -25.0 degC: FFP core-temp requirement */
    e->max_step_x10 = 50;        /* 5.0 degC per command                  */
    e->min_interval_ms = 5000;   /* demo value; a real site would use minutes */
    e->allow_remote_off = 0;
    e->alarm_x10 = -250;         /* alarm when warmer than -25.0 degC     */
    e->warning_x10 = -270;       /* warn when warmer than -27.0 degC      */
    e->alarm_delay_ms = 2000;
    e->poll_period_ms = 250;
    e->change_budget = 0;            /* off unless the profile sets it        */
    e->change_window_ms = 86400000u; /* 24 h                                  */
    e->confirm_enabled = 0;
    e->confirm_timeout_ms = 120000u; /* 2 min                                 */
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

/* a unit is 1-7 letters, digits, '%' or '/', e.g. "C", "bar", "rpm", "L/min" */
static int set_unit(char *dst, size_t n, const char *v)
{
    size_t len = strlen(v);
    if (len == 0 || len >= n) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        if (!isalnum((unsigned char)v[i]) && v[i] != '%' && v[i] != '/') {
            return -1;
        }
    }
    snprintf(dst, n, "%s", v);
    return 0;
}

/* each limit has a generic key and, for older profiles, a "_c" (degrees C) key */
static int key_is(const char *k, const char *generic, const char *celsius)
{
    return strcmp(k, generic) == 0 || strcmp(k, celsius) == 0;
}

static int set_reg(uint16_t *dst, const char *v)
{
    char *end = NULL;
    unsigned long x = strtoul(v, &end, 10);
    if (end == v || *end != '\0' || x > 9999ul) {
        return -1;
    }
    *dst = (uint16_t)x;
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
        } else if (strcmp(k, "device_name") == 0) {
            snprintf(e->device_name, sizeof e->device_name, "%s", v);
        } else if (strcmp(k, "setpoint_name") == 0) {
            snprintf(e->setpoint_name, sizeof e->setpoint_name, "%s", v);
        } else if (strcmp(k, "actuator_name") == 0) {
            snprintf(e->actuator_name, sizeof e->actuator_name, "%s", v);
        } else if (strcmp(k, "measure_name") == 0) {
            snprintf(e->measure_name, sizeof e->measure_name, "%s", v);
        } else if (strcmp(k, "unit") == 0) {
            rc = set_unit(e->unit, sizeof e->unit, v);
        } else if (strcmp(k, "reg_setpoint") == 0) {
            rc = set_reg(&e->reg_setpoint, v);
        } else if (strcmp(k, "reg_actuator") == 0) {
            rc = set_reg(&e->reg_actuator, v);
        } else if (strcmp(k, "reg_measure") == 0) {
            rc = set_reg(&e->reg_measure, v);
        } else if (strcmp(k, "reg_running") == 0) {
            rc = set_reg(&e->reg_running, v);
        } else if (strcmp(k, "modbus_address") == 0) {
            uint16_t ad = 0;
            rc = set_reg(&ad, v);
            if (rc == 0 && (ad < 1 || ad > 247)) {
                rc = -1;     /* 0 is broadcast, 248-255 are reserved */
            }
            if (rc == 0) {
                e->modbus_address = (uint8_t)ad;
            }
        } else if (key_is(k, "alarm_low", "alarm_low_c")) {
            rc = set_c10(&e->alarm_low_x10, v);
            e->low_alarm_enabled = (rc == 0);
        } else if (key_is(k, "warning_low", "warning_low_c")) {
            rc = set_c10(&e->warning_low_x10, v);
        } else if (strcmp(k, "allow_remote_actuator_off") == 0) {
            e->allow_remote_off = (strcmp(v, "1") == 0 || strcmp(v, "yes") == 0);
        } else if (key_is(k, "setpoint_min", "setpoint_min_c")) {
            rc = set_c10(&e->sp_min_x10, v);
        } else if (key_is(k, "setpoint_max", "setpoint_max_c")) {
            rc = set_c10(&e->sp_max_x10, v);
        } else if (key_is(k, "max_step", "max_step_c")) {
            rc = set_c10(&e->max_step_x10, v);
        } else if (strcmp(k, "min_interval_ms") == 0) {
            rc = set_u32(&e->min_interval_ms, v);
        } else if (strcmp(k, "allow_remote_compressor_off") == 0) {
            e->allow_remote_off = (strcmp(v, "1") == 0 || strcmp(v, "yes") == 0);
        } else if (key_is(k, "alarm_high", "alarm_c")) {
            rc = set_c10(&e->alarm_x10, v);
        } else if (key_is(k, "warning_high", "warning_c")) {
            rc = set_c10(&e->warning_x10, v);
        } else if (strcmp(k, "alarm_delay_ms") == 0) {
            rc = set_u32(&e->alarm_delay_ms, v);
        } else if (strcmp(k, "poll_period_ms") == 0) {
            rc = set_u32(&e->poll_period_ms, v);
        } else if (strcmp(k, "remote_change_budget") == 0) {
            rc = set_u32(&e->change_budget, v);
            if (rc == 0 && e->change_budget > LG_ENV_MAX_BUDGET) {
                rc = -1;
            }
        } else if (strcmp(k, "remote_change_window_s") == 0) {
            uint32_t s = 0;
            rc = set_u32(&s, v);
            if (rc == 0 && (s == 0 || s > 86400u)) {
                rc = -1;
            }
            if (rc == 0) {
                e->change_window_ms = s * 1000u;
            }
        } else if (key_is(k, "confirm_above", "confirm_above_c")) {
            rc = set_c10(&e->confirm_above_x10, v);
            e->confirm_enabled = (rc == 0);
        } else if (strcmp(k, "confirm_timeout_s") == 0) {
            uint32_t s = 0;
            rc = set_u32(&s, v);
            if (rc == 0 && (s == 0 || s > 3600u)) {
                rc = -1;
            }
            if (rc == 0) {
                e->confirm_timeout_ms = s * 1000u;
            }
        } else {
            rc = -1; /* unknown keys are errors: a typo must not silently weaken safety */
        }
        if (rc != 0) {
            bad = lineno;
        }
    }
    fclose(f);
    /* the four registers must be distinct and close enough for one block read */
    uint16_t r[4] = { e->reg_setpoint, e->reg_actuator, e->reg_measure, e->reg_running };
    uint16_t lo = r[0], hi = r[0];
    int dup = 0;
    for (int i = 0; i < 4; i++) {
        lo = r[i] < lo ? r[i] : lo;
        hi = r[i] > hi ? r[i] : hi;
        for (int j = i + 1; j < 4; j++) {
            dup |= r[i] == r[j];
        }
    }
    e->reg_first = lo;
    e->reg_count = (uint16_t)(hi - lo + 1);
    if (bad == 0 && (e->sp_min_x10 > e->sp_max_x10 || e->max_step_x10 <= 0 ||
                     e->poll_period_ms < 10 || dup || e->reg_count > 16 ||
                     (e->low_alarm_enabled && e->alarm_low_x10 >= e->alarm_x10))) {
        bad = lineno > 0 ? lineno : 1;
    }
    return bad;
}

int lg_env_in_range(const lg_envelope *e, int sp)
{
    return sp >= e->sp_min_x10 && sp <= e->sp_max_x10;
}

unsigned lg_env_changes_in_window(const lg_envelope *e, const lg_env_state *st, uint64_t now_ms)
{
    unsigned c = 0;
    for (unsigned i = 0; i < st->nchanges; i++) {
        if (now_ms - st->change_ms[i] < e->change_window_ms) {
            c++;
        }
    }
    return c;
}

int lg_env_check_budget(const lg_envelope *e, const lg_env_state *st, uint64_t now_ms,
                        char *reason, size_t n)
{
    if (e->change_budget == 0) {
        snprintf(reason, n, "no change budget configured");
        return 1;
    }
    unsigned used = lg_env_changes_in_window(e, st, now_ms);
    if (used >= e->change_budget) {
        snprintf(reason, n,
                 "remote change budget used up: %u remote changes in the last %u h; "
                 "further changes must be made on site",
                 used, (unsigned)(e->change_window_ms / 3600000u));
        return 0;
    }
    snprintf(reason, n, "within change budget (%u of %u used)", used, (unsigned)e->change_budget);
    return 1;
}

void lg_env_record_change(const lg_envelope *e, lg_env_state *st, uint64_t now_ms)
{
    /* drop entries outside the window, then append (oldest dropped if full) */
    unsigned k = 0;
    for (unsigned i = 0; i < st->nchanges; i++) {
        if (now_ms - st->change_ms[i] < e->change_window_ms) {
            st->change_ms[k++] = st->change_ms[i];
        }
    }
    if (k == LG_ENV_MAX_BUDGET) {
        memmove(st->change_ms, st->change_ms + 1, (LG_ENV_MAX_BUDGET - 1) * sizeof st->change_ms[0]);
        k--;
    }
    st->change_ms[k++] = now_ms;
    st->nchanges = k;
}

int lg_env_needs_confirm(const lg_envelope *e, int sp)
{
    return e->confirm_enabled && sp > e->confirm_above_x10;
}

int lg_env_check_setpoint(const lg_envelope *e, const lg_env_state *st,
                          int req, uint64_t now_ms, char *reason, size_t n)
{
    char a[16], b[16], c[16];
    if (!lg_env_in_range(e, req)) {
        lg_fmt_c10(a, sizeof a, req);
        lg_fmt_c10(b, sizeof b, e->sp_min_x10);
        lg_fmt_c10(c, sizeof c, e->sp_max_x10);
        snprintf(reason, n, "setpoint %s %s is outside the safe range [%s, %s] %s for profile '%s'",
                 a, e->unit, b, c, e->unit, e->profile);
        return 0;
    }
    int step = req - st->approved_sp_x10;
    if (step < 0) {
        step = -step;
    }
    if (step > e->max_step_x10) {
        lg_fmt_c10(a, sizeof a, step);
        lg_fmt_c10(b, sizeof b, e->max_step_x10);
        snprintf(reason, n, "change of %s %s in one command exceeds the maximum step of %s %s",
                 a, e->unit, b, e->unit);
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
        snprintf(reason, n, "switching the %s off remotely is not allowed for profile '%s'",
                 e->actuator_name, e->profile);
        return 0;
    }
    snprintf(reason, n, "within envelope");
    return 1;
}
