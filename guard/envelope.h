/*
 * The physical safety envelope: what a command is allowed to do to the device,
 * whoever sends it and however "authorised" the channel looks.
 */
#ifndef LG_ENVELOPE_H
#define LG_ENVELOPE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char     profile[48];          /* e.g. "fresh-frozen-plasma"                   */
    int      sp_min_x10;           /* lowest allowed setpoint, degC x10            */
    int      sp_max_x10;           /* highest allowed setpoint, degC x10           */
    int      max_step_x10;         /* largest change allowed in one command        */
    uint32_t min_interval_ms;      /* minimum time between accepted changes        */
    int      allow_remote_off;     /* may the network switch the compressor off?   */
    int      alarm_x10;            /* cabinet temperature that raises an alarm     */
    int      warning_x10;          /* cabinet temperature that raises a warning    */
    uint32_t alarm_delay_ms;       /* how long above alarm_x10 before alarming     */
    uint32_t poll_period_ms;       /* how often the guard reads the device         */
} lg_envelope;

typedef struct {
    int      approved_sp_x10;      /* the setpoint the guard last approved         */
    uint64_t last_change_ms;       /* when it was approved (0 = never)             */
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

#endif /* LG_ENVELOPE_H */
