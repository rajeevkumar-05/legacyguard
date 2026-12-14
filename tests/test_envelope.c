/* Unit tests for the safety envelope: the logic every command must pass. */
#include "../guard/envelope.h"
#include "../common/lg_common.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } \
                              else { printf("ok:   %s\n", msg); } } while (0)

int main(void)
{
    lg_envelope e;
    lg_envelope_defaults(&e);
    lg_env_state st = { .approved_sp_x10 = -300 };
    char why[200];

    CHECK(lg_env_check_setpoint(&e, &st, -320, 10000, why, sizeof why) == 1,
          "-32.0 C from -30.0 C is accepted");
    CHECK(lg_env_check_setpoint(&e, &st, 1100, 10000, why, sizeof why) == 0,
          "110.0 C (the Nov 2026 attack value) is rejected");
    CHECK(strstr(why, "outside the safe range") != NULL, "...because it is outside the range");
    CHECK(lg_env_check_setpoint(&e, &st, -240, 10000, why, sizeof why) == 0,
          "-24.0 C is rejected (plasma must stay at -25 C or colder)");
    CHECK(lg_env_check_setpoint(&e, &st, -250, 10000, why, sizeof why) == 1,
          "-25.0 C (the limit itself) is accepted");
    CHECK(lg_env_check_setpoint(&e, &st, -410, 10000, why, sizeof why) == 0,
          "-41.0 C is rejected (below the configured minimum)");
    CHECK(lg_env_check_setpoint(&e, &st, -400, 10000, why, sizeof why) == 0,
          "-40.0 C in one jump from -30.0 C is rejected (max step 5 C)");
    CHECK(strstr(why, "maximum step") != NULL, "...because of the step limit");

    lg_env_state recent = { .approved_sp_x10 = -300, .last_change_ms = 9000 };
    CHECK(lg_env_check_setpoint(&e, &recent, -310, 10000, why, sizeof why) == 0,
          "a second change 1 s after the last one is rejected (rate limit)");
    CHECK(lg_env_check_setpoint(&e, &recent, -310, 14000, why, sizeof why) == 1,
          "the same change 5 s later is accepted");

    CHECK(lg_env_check_compressor(&e, 0, why, sizeof why) == 0,
          "remote compressor OFF is rejected");
    CHECK(lg_env_check_compressor(&e, 1, why, sizeof why) == 1, "remote compressor ON is accepted");

    /* config file: unknown keys must make the guard refuse to start */
    FILE *f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "# test\nprofile = vaccine\nsetpoint_min_c = 2\nsetpoint_max_c = 8\n"
               "max_step_c = 1.5\nalarm_c = 8\nwarning_c = 7\n");
    fclose(f);
    lg_envelope v;
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 0, "vaccine profile loads");
    CHECK(v.sp_min_x10 == 20 && v.sp_max_x10 == 80 && v.max_step_x10 == 15,
          "vaccine profile values parsed (2.0..8.0 C, step 1.5 C)");

    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "setpoint_max_c = -25\nsetpoint_maximum_c = 200\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 2,
          "a misspelled key is an error (line 2), not silently ignored");

    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "setpoint_min_c = -20\nsetpoint_max_c = -30\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") != 0, "min > max is rejected");

    /* --- defences against valid (stolen) credentials --- */
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "remote_change_budget = 3\nremote_change_window_s = 3600\n"
               "confirm_above_c = -28\nconfirm_timeout_s = 120\n");
    fclose(f);
    lg_envelope b;
    lg_envelope_defaults(&b);
    CHECK(lg_envelope_load(&b, "/tmp/lg_test_env.conf") == 0, "budget and confirmation keys load");
    CHECK(b.change_budget == 3 && b.change_window_ms == 3600000u && b.confirm_enabled &&
              b.confirm_above_x10 == -280 && b.confirm_timeout_ms == 120000u,
          "budget 3 per 1 h, confirm above -28.0 C, 120 s timeout parsed");

    lg_env_state bs = { .approved_sp_x10 = -300 };
    uint64_t t0 = 1000000;
    CHECK(lg_env_check_budget(&b, &bs, t0, why, sizeof why) == 1, "first remote change is within budget");
    lg_env_record_change(&b, &bs, t0);
    lg_env_record_change(&b, &bs, t0 + 10000);
    lg_env_record_change(&b, &bs, t0 + 20000);
    CHECK(lg_env_changes_in_window(&b, &bs, t0 + 30000) == 3, "three changes counted in the window");
    CHECK(lg_env_check_budget(&b, &bs, t0 + 30000, why, sizeof why) == 0,
          "a fourth remote change within the window is refused");
    CHECK(strstr(why, "budget used up") != NULL, "...because the budget is used up");
    CHECK(lg_env_check_budget(&b, &bs, t0 + 3600000u + 1, why, sizeof why) == 1,
          "after the first change leaves the window, one more is allowed");

    CHECK(lg_env_needs_confirm(&b, -260) == 1, "-26.0 C needs on-site confirmation (above -28 C)");
    CHECK(lg_env_needs_confirm(&b, -280) == 0, "-28.0 C (the threshold itself) does not");
    CHECK(lg_env_needs_confirm(&b, -320) == 0, "-32.0 C does not");
    lg_envelope_defaults(&v);
    CHECK(lg_env_needs_confirm(&v, -250) == 0 && v.change_budget == 0,
          "defaults: no confirmation zone and no budget unless the profile sets them");

    /* --- device profiles: same guard, a different device --- */
    lg_envelope_defaults(&v);
    CHECK(v.reg_setpoint == 0 && v.reg_actuator == 1 && v.reg_measure == 2 && v.reg_running == 3 &&
              v.reg_first == 0 && v.reg_count == 4 && strcmp(v.actuator_name, "compressor") == 0,
          "defaults describe the plasma freezer (registers 0..3, compressor)");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "device_name = Platelet incubator\nactuator_name = agitator\n"
               "reg_setpoint = 10\nreg_actuator = 11\nreg_measure = 12\nreg_running = 13\n"
               "setpoint_min_c = 20\nsetpoint_max_c = 24\nalarm_c = 24\nwarning_c = 23.5\n"
               "alarm_low_c = 20\nwarning_low_c = 20.5\nallow_remote_actuator_off = no\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 0, "a platelet incubator profile loads");
    CHECK(v.reg_first == 10 && v.reg_count == 4 && v.reg_measure == 12,
          "its registers are read as one block at 10..13");
    CHECK(v.low_alarm_enabled && v.alarm_low_x10 == 200 && v.warning_low_x10 == 205,
          "low-side alarm at 20.0 C, warning at 20.5 C");
    CHECK(strcmp(v.actuator_name, "agitator") == 0 && !v.allow_remote_off,
          "the actuator is the agitator, and it may not be switched off remotely");
    CHECK(lg_env_check_compressor(&v, 0, why, sizeof why) == 0 && strstr(why, "agitator") != NULL,
          "a remote 'agitator off' is refused, and the reason names the agitator");

    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "reg_setpoint = 5\nreg_actuator = 5\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") != 0, "two roles on one register is an error");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "reg_setpoint = 0\nreg_running = 40\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") != 0, "registers more than 16 apart are an error");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "alarm_c = 24\nalarm_low_c = 30\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") != 0, "a low alarm above the high alarm is an error");

    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "remote_change_budget = 99\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 1, "a budget above 32 is an error");

    /* --- a device that is not a fridge: generic keys and a unit --- */
    lg_envelope_defaults(&v);
    CHECK(strcmp(v.unit, "C") == 0, "the default unit is degrees C");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "device_name = Water booster pump\nactuator_name = pump\nunit = bar\n"
               "setpoint_min = 3\nsetpoint_max = 5\nmax_step = 0.5\n"
               "alarm_high = 6\nwarning_high = 5.5\nalarm_low = 2\nwarning_low = 2.5\n"
               "confirm_above = 4.5\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 0, "a water-pump profile (bar) loads");
    CHECK(strcmp(v.unit, "bar") == 0 && v.sp_min_x10 == 30 && v.sp_max_x10 == 50 && v.max_step_x10 == 5 &&
              v.alarm_x10 == 60 && v.warning_x10 == 55 && v.low_alarm_enabled && v.alarm_low_x10 == 20 &&
              v.confirm_enabled && v.confirm_above_x10 == 45,
          "generic keys parsed: 3..5 bar, step 0.5, alarms 2 / 6 bar, confirm above 4.5");
    lg_env_state ps = { .approved_sp_x10 = 40 };
    CHECK(lg_env_check_setpoint(&v, &ps, 1100, 10000, why, sizeof why) == 0 &&
              strstr(why, "110.0 bar") != NULL && strstr(why, "[3.0, 5.0] bar") != NULL,
          "110 bar is rejected, and the reason is in bar");
    CHECK(lg_env_check_setpoint(&v, &ps, 50, 10000, why, sizeof why) == 0 && strstr(why, "0.5 bar") != NULL,
          "4.0 -> 5.0 bar in one step is rejected (max step 0.5 bar)");
    CHECK(lg_env_check_setpoint(&v, &ps, 45, 10000, why, sizeof why) == 1, "4.0 -> 4.5 bar is accepted");
    CHECK(lg_env_needs_confirm(&v, 48) == 1 && lg_env_needs_confirm(&v, 45) == 0,
          "4.8 bar needs on-site confirmation, 4.5 bar does not");
    CHECK(lg_env_check_compressor(&v, 0, why, sizeof why) == 0 && strstr(why, "pump") != NULL,
          "a remote 'pump off' is refused, and the reason names the pump");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "unit = b ar\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 1, "a unit with a space is an error");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "unit = kilopascal\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 1, "a unit longer than 7 characters is an error");

    /* real devices: the Modbus address is part of the profile */
    lg_envelope_defaults(&v);
    CHECK(v.modbus_address == 1, "the Modbus address defaults to 1 (what the simulator answers to)");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "modbus_address = 17\n");
    fclose(f);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 0 && v.modbus_address == 17,
          "modbus_address = 17 is read from the profile");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "modbus_address = 0\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 1, "address 0 (broadcast) is an error");
    f = fopen("/tmp/lg_test_env.conf", "w");
    fprintf(f, "modbus_address = 248\n");
    fclose(f);
    lg_envelope_defaults(&v);
    CHECK(lg_envelope_load(&v, "/tmp/lg_test_env.conf") == 1, "address 248 (reserved) is an error");
    remove("/tmp/lg_test_env.conf");

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "ALL PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
