/*
 * The device profile and its physical safety envelope: what the device is,
 * where its registers are, and what a command is allowed to do to it, whoever
 * sends it and however "authorised" the channel looks.
 *
 * A profile describes a legacy controller with one controlled value (a
 * setpoint), one part that must keep running (compressor, agitator, pump...),
 * one measured value with high and/or low alarms, and a "running" flag.
 * The value can be in any unit (degrees C, bar, rpm...): "unit" names it.
 * Defaults describe the plasma freezer, so older profiles still load.
 */
#ifndef LG_ENVELOPE_H
#define LG_ENVELOPE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char     profile[48];          /* e.g. "fresh-frozen-plasma"                   */
    /* --- what the device is (labels for logs and the dashboard) --- */
    char     device_name[48];      /* e.g. "Plasma freezer"                        */
    char     setpoint_name[24];    /* e.g. "setpoint"                              */
    char     actuator_name[24];    /* the part that must keep running: "compressor" */
    char     measure_name[32];     /* e.g. "cabinet temperature"                   */
    char     unit[8];              /* unit of setpoint and measurement: "C", "bar"  */
    /* --- where its Modbus holding registers are --- */
    uint16_t reg_setpoint;         /* RW, signed, unit x10                         */
    uint16_t reg_actuator;         /* RW, 0/1: actuator enable                     */
    uint16_t reg_measure;          /* RO, signed, unit x10                         */
    uint16_t reg_running;          /* RO, 0/1: actuator running right now          */
    uint16_t reg_first, reg_count; /* derived: one block read covers all four      */
    uint8_t  modbus_address;       /* the device's Modbus slave address (1-247)    */
    int      low_alarm_enabled;    /* 1 = also alarm when the value is too LOW     */
    int      alarm_low_x10;
    int      warning_low_x10;
    int      sp_min_x10;           /* lowest allowed setpoint, degC x10            */
    int      sp_max_x10;           /* highest allowed setpoint, degC x10           */
    int      max_step_x10;         /* largest change allowed in one command        */
    uint32_t min_interval_ms;      /* minimum time between accepted changes        */
    int      allow_remote_off;     /* may the network switch the compressor off?   */
    int      alarm_x10;            /* cabinet temperature that raises an alarm     */
    int      warning_x10;          /* cabinet temperature that raises a warning    */
    uint32_t alarm_delay_ms;       /* how long above alarm_x10 before alarming     */
    uint32_t poll_period_ms;       /* how often the guard reads the device         */
    /* --- defences against someone with VALID credentials (all optional) --- */
    uint32_t change_budget;        /* max accepted remote changes per window, 0 = no limit */
    uint32_t change_window_ms;     /* the budget window (default 24 h)             */
    int      confirm_enabled;      /* 1 = setpoints above confirm_above_x10 need   */
    int      confirm_above_x10;    /*     someone at the device to confirm them    */
    uint32_t confirm_timeout_ms;   /* an unconfirmed request expires after this    */
} lg_envelope;

#define LG_ENV_MAX_BUDGET 32

typedef struct {
    int      approved_sp_x10;      /* the setpoint the guard last approved         */
    uint64_t last_change_ms;       /* when it was approved (0 = never)             */
    uint64_t change_ms[LG_ENV_MAX_BUDGET]; /* times of recent accepted remote changes */
    unsigned nchanges;             /* how many of change_ms are in use             */
} lg_env_state;

/* Defaults: fresh frozen plasma must be kept at -25 degC or colder. */
void lg_envelope_defaults(lg_envelope *e);

/*
 * Load "key = value" lines from a file over the defaults.
 * Returns 0 on success, -1 if the file can't be read, >0 = line number of a bad line.
 */
int  lg_envelope_load(lg_envelope *e, const char *path);

/* Return 1 if allowed. Otherwise 0, with a human-readable reason. */
int  lg_env_check_setpoint(const lg_envelope *e, const lg_env_state *st,
                           int req_x10, uint64_t now_ms, char *reason, size_t n);
int  lg_env_check_compressor(const lg_envelope *e, int on, char *reason, size_t n);

/* Is a setpoint inside the allowed range at all (used for tamper checks)? */
int  lg_env_in_range(const lg_envelope *e, int sp_x10);

/*
 * Change budget: how many remote changes were accepted inside the window that
 * ends at now_ms. lg_env_check_budget() returns 1 if one more is allowed,
 * otherwise 0 with a reason. lg_env_record_change() counts an accepted change.
 */
unsigned lg_env_changes_in_window(const lg_envelope *e, const lg_env_state *st, uint64_t now_ms);
int  lg_env_check_budget(const lg_envelope *e, const lg_env_state *st, uint64_t now_ms,
                         char *reason, size_t n);
void lg_env_record_change(const lg_envelope *e, lg_env_state *st, uint64_t now_ms);

/* Does this setpoint need on-site confirmation before it is applied? */
int  lg_env_needs_confirm(const lg_envelope *e, int sp_x10);

#endif /* LG_ENVELOPE_H */
