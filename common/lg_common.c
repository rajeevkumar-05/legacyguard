#define _GNU_SOURCE
#include "lg_common.h"

#include <errno.h>
#include <grp.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNX__
#include <sys/procmgr.h>
#endif

uint64_t lg_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

uint64_t lg_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

void lg_sleep_ms(unsigned ms)
{
    struct timespec ts = { ms / 1000u, (long)(ms % 1000u) * 1000000L };
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
}

void lg_timestamp(char *buf, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(buf, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
}

void lg_log(const char *who, const char *fmt, ...)
{
    char ts[32];
    lg_timestamp(ts, sizeof ts);
    fprintf(stderr, "%s [%s] ", ts, who);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void lg_fmt_c10(char *buf, size_t n, int v)
{
    int neg = v < 0;
    int a = neg ? -v : v;
    snprintf(buf, n, "%s%d.%d", neg ? "-" : "", a / 10, a % 10);
}

int lg_parse_c10(const char *s, int *out)
{
    if (s == NULL || *s == '\0') {
        return -1;
    }
    char *end = NULL;
    errno = 0;
    double d = strtod(s, &end);
    if (errno != 0 || end == s || *end != '\0') {
        return -1;
    }
    if (d < -3000.0 || d > 3000.0) { /* keep within int16 x10 range */
        return -1;
    }
    *out = (int)(d * 10.0 + (d < 0 ? -0.5 : 0.5));
    return 0;
}

void lg_json_escape(char *dst, size_t n, const char *src)
{
    size_t o = 0;
    for (; *src != '\0' && o + 7 < n; src++) {
        unsigned char c = (unsigned char)*src;
        if (c == '"' || c == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c < 0x20) {
            o += (size_t)snprintf(dst + o, n - o, "\\u%04x", c);
        } else {
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
}

int lg_set_thread_priority(int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

int lg_drop_privileges(uid_t uid, gid_t gid, const char *who)
{
    if (uid == 0 || gid == 0) {
        /* also what atoi() returns for a typo such as "--uid alarm" */
        lg_log(who, "refusing uid/gid 0: a LegacyGuard process must never keep root");
        return -1;
    }
    if (geteuid() == 0) {
        (void)setgroups(0, NULL);
        if (setgid(gid) != 0) {
            lg_log(who, "setgid(%d) failed: %s", (int)gid, strerror(errno));
            return -1;
        }
        if (setuid(uid) != 0) {
            lg_log(who, "setuid(%d) failed: %s", (int)uid, strerror(errno));
            return -1;
        }
    }
#ifdef __QNX__
    /*
     * Deny and lock every procmgr ability for the non-root domain, so that
     * even if this process is compromised it cannot regain privileges.
     * Pattern from the QNX 8.0 Programmer's Guide ("Dropping an ability").
     */
    if (procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY |
                           PROCMGR_AOP_LOCK | PROCMGR_AID_EOL) != EOK) {
        lg_log(who, "procmgr_ability(deny+lock all) failed");
        return -1;
    }
    lg_log(who, "privileges dropped: uid=%d, all QNX abilities denied and locked",
           (int)getuid());
#else
    lg_log(who, "privileges dropped: uid=%d (Linux test build: no QNX abilities)",
           (int)getuid());
#endif
    return 0;
}

/*
 * LG_RUN_DIR lives in world-writable /tmp, so do not trust whatever is there:
 * it must be a real directory (not a symlink), owned by root or by us, and not
 * writable by group or others. Otherwise a local user could pre-create it and
 * redirect the audit log or plant state written by a root process.
 */
static int run_dir_ok(void)
{
    struct stat st;
    if (lstat(LG_RUN_DIR, &st) != 0) {
        return -1;
    }
    if (!S_ISDIR(st.st_mode) || (st.st_uid != 0 && st.st_uid != geteuid()) ||
        (st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        errno = EPERM;
        return -2;
    }
    return 0;
}

int lg_ensure_run_dir(void)
{
    int rc = run_dir_ok();
    if (rc == 0) {
        return 0; /* already there: don't ask to create it (a security policy may refuse) */
    }
    if (rc == -2) {
        return -1; /* exists but unsafe: refuse */
    }
    if (mkdir(LG_RUN_DIR, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return run_dir_ok() == 0 ? 0 : -1; /* re-check: someone may have raced us */
}
