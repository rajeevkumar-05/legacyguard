#!/bin/sh
# TEST ONLY: run the Linux host build (not the submission). Needs root for uid separation.
DIR=$(cd "$(dirname "$0")/.." && pwd); B=$DIR/build/host
pkill -f "$B/lg_" 2>/dev/null; sleep 0.5; rm -rf /tmp/lg
"$B/lg_legacy" > /tmp/lg-legacy.log 2>&1 & sleep 0.5
if [ "$1" = unprotected ]; then
  "$B/lg_agent" --web "$DIR/web" --unsafe-direct pty:/tmp/lg/serial0 > /tmp/lg-agent.log 2>&1 &
else
  "$B/lg_guard" --envelope "$DIR/config/plasma.conf" --access "$DIR/config/access.conf" > /tmp/lg-guard.log 2>&1 & sleep 1
  "$B/lg_agent" --web "$DIR/web" > /tmp/lg-agent.log 2>&1 &
  "$B/lg_plugin_alarm" > /tmp/lg-plugin-alarm.log 2>&1 &
fi
sleep 1; echo "dashboard: http://127.0.0.1:8080/"
