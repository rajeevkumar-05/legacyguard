/*
 * LegacyGuard - shared definitions.
 *
 * Builds on QNX 8.0 (qcc) and, for development testing only, on Linux (gcc).
 * QNX-specific code is guarded by __QNX__.
 */
#ifndef LG_COMMON_H
#define LG_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* Runtime directory shared by the three processes. */
#define LG_RUN_DIR        "/tmp/lg"
#define LG_AUDIT_LOG      LG_RUN_DIR "/audit.log"
#define LG_PLANT_STATE    LG_RUN_DIR "/plant.json"
#define LG_DEFAULT_LINK   "pty:" LG_RUN_DIR "/serial0"

/* Name the guard registers for QNX message passing (/dev/name/local/legacyguard). */
#define LG_IPC_NAME       "legacyguard"

/* Separate identities: the guard and the untrusted agent never share a uid. */
#define LG_GUARD_UID      1001
#define LG_AGENT_UID      1002

/* Modbus RTU register map of the simulated legacy freezer controller. */
#define LG_MB_SLAVE_ID         1
/* Default (plasma freezer) register map. The real addresses come from the device
 * profile (reg_setpoint, reg_actuator, reg_measure, reg_running): guard/envelope.h. */
#define LG_REG_SETPOINT        0  /* RW: setpoint, degC x10, signed            */
#define LG_REG_COMP_ENABLE     1  /* RW: compressor master enable (0/1)        */
#define LG_REG_TEMPERATURE     2  /* RO: cabinet temperature, degC x10, signed */
#define LG_REG_COMP_RUNNING    3  /* RO: compressor currently running (0/1)    */
#define LG_REG_COUNT           4

uint64_t lg_now_ms(void);
uint64_t lg_now_us(void);
void     lg_sleep_ms(unsigned ms);

/* Timestamped log line to stderr. */
void lg_log(const char *who, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* ISO-8601 UTC timestamp, e.g. 2026-12-12T13:40:01Z. */
void lg_timestamp(char *buf, size_t n);

/* Format a degC x10 value as "-30.0". */
void lg_fmt_c10(char *buf, size_t n, int value_x10);

/* Parse "-30.5" into degC x10. Returns 0 on success. */
int  lg_parse_c10(const char *s, int *out_x10);

/* Escape a string for inclusion inside a JSON string literal. */
void lg_json_escape(char *dst, size_t n, const char *src);

/*
 * Set the calling thread's scheduling priority (SCHED_FIFO on QNX).
 * Returns 0 on success. On Linux without privileges this fails harmlessly.
 */
int  lg_set_thread_priority(int prio);

/*
 * Permanently give up privileges: switch to uid/gid (if running as root),
 * then on QNX deny AND lock every remaining procmgr ability so the process
 * can never regain them. Returns 0 on success.
 */
int  lg_drop_privileges(uid_t uid, gid_t gid, const char *who);

/* Make sure LG_RUN_DIR exists. */
int  lg_ensure_run_dir(void);

#endif /* LG_COMMON_H */
