#!/bin/sh
# Checks your answer to the codelab's final challenge (docs/CODELAB.md, step 16):
# the greenhouse irrigation controller. Run it on the QNX target:
#
#   sh /data/legacyguard/scripts/check-challenge.sh /data/legacyguard/config/greenhouse.conf
#
# It restarts LegacyGuard with your profile, then tests the behaviour the
# grower asked for, through the same dashboard API an attacker would use.
# It takes about 40 s (changes must be 5 s apart). It does not look at how you
# wrote the profile, only at what the guard does with it.
CONF=${1:?usage: check-challenge.sh <your profile .conf>}
D=$(cd "$(dirname "$0")/.." && pwd)
pass=0; fail=0
expect() { # name, text, extended regex
    if echo "$1" | grep -q . && echo "$2" | tr '\n' ' ' | grep -Eq -e "$3"; then
        echo "PASS  $1"; pass=$((pass + 1))
    else
        echo "FAIL  $1"; echo "      got: $(echo "$2" | tr '\n' ' ' | cut -c1-200)"; fail=$((fail + 1))
    fi
}
post() { curl -s -X POST "http://127.0.0.1:8080$1"; }

[ -f "$CONF" ] || { echo "no such file: $CONF"; exit 2; }
echo "== starting LegacyGuard with $CONF"
CONF="$CONF" sh "$D/scripts/run-qnx.sh" > /tmp/lg-challenge-start.log 2>&1 < /dev/null
sleep 2
S=$(curl -s http://127.0.0.1:8080/api/state)
expect "1 the guard accepted your profile and is running" "$S" '"guard":\{"temperature_c"'
if ! echo "$S" | grep -q '"guard":{"temperature_c"'; then
    echo "      the guard did not start: see /tmp/lg-guard.log (a typo in a key stops it, on purpose)"
    tail -3 /tmp/lg-guard.log
    echo "== $pass passed, $((fail)) failed"; exit 1
fi
expect "2 the value is in L/min" "$S" '"unit":"L/min"'
expect "3 the guard reads the device at registers 8..11 (setpoint 12.0)" "$S" '"device_setpoint_c":12\.0'
expect "4 safe range 8..15, step 2, alarms 5 and 18, confirm above 13" "$S" \
    '"min_c":8\.0,"max_c":15\.0,"step_c":2\.0,"alarm_c":18\.0,"alarm_low_c":5\.0,"confirm_above_c":13\.0,"confirm":1'
expect "5 budget of 4 remote changes" "$S" '"budget_max":4'
expect "6 30 L/min is rejected" "$(post '/api/setpoint?c=30')" '"REJECTED".*outside the safe range \[8\.0, 15\.0\] L/min'
expect "7 7 L/min is rejected" "$(post '/api/setpoint?c=7')" '"REJECTED".*outside the safe range'
expect "8 12 -> 15 in one step is rejected" "$(post '/api/setpoint?c=15')" 'maximum step of 2\.0 L/min'
expect "9 switching the pump off remotely is rejected" "$(post '/api/compressor?on=0')" '"REJECTED".*pump'
expect "10 12 -> 13 is accepted" "$(post '/api/setpoint?c=13')" '"ACCEPTED"'
sleep 6
expect "11 13 -> 14 is held for the grower" "$(post '/api/setpoint?c=14')" '"PENDING"'
expect "12 the on-site panel confirms 14" "$(sh "$D/scripts/panel-qnx.sh" confirm 14 2>&1)" 'OK: setpoint 14\.0 L/min confirmed'
curl -s -X POST "http://127.0.0.1:5020/maint/setpoint?c=25" > /dev/null
sleep 2
expect "13 a back-door change to 25 L/min is restored" "$(grep TAMPER /tmp/lg/audit.log | tail -1)" \
    '25\.0 L/min behind the guard: restored to 14\.0 L/min'
sleep 4
expect "14 third remote change (14 -> 13) is accepted" "$(post '/api/setpoint?c=13')" '"ACCEPTED"'
sleep 6
expect "15 fourth remote change (13 -> 12) is accepted" "$(post '/api/setpoint?c=12')" '"ACCEPTED"'
sleep 6
expect "16 a fifth remote change is refused (budget)" "$(post '/api/setpoint?c=11')" 'budget used up'
echo "== $pass passed, $fail failed"
[ "$fail" -eq 0 ] && echo "Challenge complete. Now answer the design questions in step 16." || \
    echo "Not yet: read the FAIL lines, fix your profile, deploy it, and run this again."
[ "$fail" -eq 0 ]
