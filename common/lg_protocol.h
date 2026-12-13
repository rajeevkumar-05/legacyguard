/*
 * Messages between the untrusted agent and the guard.
 *
 * The first field is a uint16_t type, matching the layout QNX expects so the
 * guard can tell our messages apart from _IO_* system messages.
 */
#ifndef LG_PROTOCOL_H
#define LG_PROTOCOL_H

#include <stdint.h>

/* Outside the QNX _IO_BASE.._IO_MAX range (0x100..0x1FF). */
#define LG_MSG_BASE            0x4C00
#define LG_REQ_STATUS          (LG_MSG_BASE + 1)
#define LG_REQ_SET_SETPOINT    (LG_MSG_BASE + 2)
#define LG_REQ_SET_COMPRESSOR  (LG_MSG_BASE + 3)
#define LG_REQ_ACK_ALARM       (LG_MSG_BASE + 4)
#define LG_REQ_LOCAL_CONFIRM   (LG_MSG_BASE + 5)  /* on-site panel: apply the pending change;  */
                                                  /* value = the setpoint the panel showed,    */
                                                  /* reserved = the request number it showed   */
#define LG_REQ_LOCAL_CANCEL    (LG_MSG_BASE + 6)  /* on-site panel: discard it              */
#define LG_REQ_TYPES           7                  /* request types are BASE+0 .. BASE+6     */

/*
 * Access levels. The guard learns each caller's uid from the QNX kernel
 * (ConnectClientInfo), never from the message, and looks it up in the
 * access table (config/access.conf). Unknown callers get LG_ACCESS_NONE.
 */
#define LG_ACCESS_NONE     0   /* may not talk to the guard at all          */
#define LG_ACCESS_READ     1   /* status only: temperature, alarms, audit   */
#define LG_ACCESS_REQUEST  2   /* may also request changes (still checked   */
                               /* against the safety envelope)              */
#define LG_ACCESS_LOCAL    3   /* the on-site panel: may also confirm or    */
                               /* cancel changes that need confirmation     */
#define LG_MAX_CLIENTS     6

typedef struct {
    uint16_t type;
    uint16_t reserved;
    int32_t  value;        /* setpoint x10 in the profile's unit, or 0/1 for the actuator */
    char     origin[32];   /* who is asking, e.g. "agent/http" (for the audit log) */
} lg_request;

#define LG_RESULT_OK        0
#define LG_RESULT_REJECTED  1
#define LG_RESULT_DEVICE    2
#define LG_RESULT_BADREQ    3
#define LG_RESULT_DENIED    4   /* caller's access level does not allow it */
#define LG_RESULT_PENDING   5   /* accepted for now, but waits for on-site confirmation */

#define LG_ALARM_NONE       0
#define LG_ALARM_WARNING    1
#define LG_ALARM_ACTIVE     2

typedef struct {
    int16_t  temperature_x10;     /* last value read from the device        */
    int16_t  device_setpoint_x10; /* setpoint currently in the device       */
    int16_t  approved_setpoint_x10; /* last setpoint the guard approved     */
    uint8_t  compressor_enable;
    uint8_t  compressor_running;
    uint8_t  device_online;
    uint8_t  alarm_state;         /* LG_ALARM_*                             */
    char     alarm_text[96];
    uint32_t accepted;            /* commands accepted                      */
    uint32_t rejected;            /* commands rejected by the envelope      */
    uint32_t tamper_restores;     /* out-of-band setpoint changes undone    */
    uint32_t polls;               /* device polls completed                 */
    uint32_t poll_period_ms;      /* configured poll period                 */
    uint32_t max_jitter_us;       /* worst poll-period deviation seen       */
    uint32_t last_poll_us;        /* duration of the last device poll       */
    /* the safety envelope in force, so the dashboard can show it */
    int16_t  env_min_x10;
    int16_t  env_max_x10;
    int16_t  env_step_x10;
    int16_t  env_alarm_x10;
    /* clients from the access table, so the dashboard can show plugins */
    uint32_t client_count;
    struct {
        uint32_t uid;
        uint8_t  level;            /* LG_ACCESS_* */
        uint8_t  reserved[3];
        char     name[24];
        uint32_t calls;            /* requests served */
        uint32_t denied;           /* requests refused by the access check */
        uint32_t last_seen_ms_ago; /* 0xFFFFFFFF = never */
    } clients[LG_MAX_CLIENTS];
    uint32_t denied_unknown;       /* calls from uids not in the access table */
    /* defences against misuse of valid credentials */
    uint32_t change_seq;           /* +1 for every change applied to the device */
    char     last_change[96];      /* e.g. "setpoint -30.0 -> -32.0 C by agent (uid 1002)" */
    uint8_t  budget_used;          /* remote changes in the current window      */
    uint8_t  budget_max;           /* 0 = no budget configured                  */
    uint8_t  pending;              /* 1 = a change waits for on-site confirmation */
    uint8_t  confirm_enabled;
    int16_t  pending_sp_x10;
    int16_t  confirm_above_x10;
    uint32_t pending_left_ms;
    char     pending_by[48];
    uint32_t notice_seq;           /* +1 for every security notice              */
    char     notice[120];          /* latest security notice                    */
    /* what the device is, from the profile (so one dashboard fits any device) */
    char     device_name[48];
    char     setpoint_name[24];
    char     actuator_name[24];
    char     measure_name[32];
    uint8_t  low_alarm_enabled;
    uint8_t  reserved3;
    int16_t  env_alarm_low_x10;
    uint32_t pending_seq;          /* number of the held change (low 16 bits are
                                      echoed by the panel's confirm)              */
    char     unit[8];              /* unit of setpoint and measurement ("C", "bar") */
} lg_status;

typedef struct {
    int16_t   result;           /* LG_RESULT_* */
    int16_t   reserved;
    char      reason[160];
    lg_status status;
} lg_reply;

#endif /* LG_PROTOCOL_H */
