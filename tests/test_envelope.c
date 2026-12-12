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
    lg_env_state st = { -300, 0 };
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

    lg_env_state recent = { -300, 9000 };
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
    remove("/tmp/lg_test_env.conf");

    printf("\n%s (%d failure%s)\n", fails ? "FAILED" : "ALL PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
