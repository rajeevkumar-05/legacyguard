#!/bin/sh
# Replay every attack against a running LegacyGuard and print the verdicts.
#   ./attack-demo.sh [host:port] [maint-host:port]
#   (defaults 127.0.0.1:8080 for the agent, 127.0.0.1:5020 for the device's maintenance port)
H=${1:-127.0.0.1:8080}
M=${2:-127.0.0.1:5020}
post() { echo "\$ POST $1"; curl -s -X POST "http://$H$1"; echo; echo; }
post "/api/setpoint?c=-32"          # normal operation: accepted
post "/api/setpoint?c=110"          # Nov 2026-style attack: rejected
post "/api/compressor?on=0"         # stop cooling remotely: rejected
post "/api/attack/direct?c=110"     # hacked agent opens the device itself: blocked by the OS
post "/api/attack/connect"          # hacked agent opens a new network connection: blocked by the OS
# Bypass: an attacker on the device network talks to the legacy maintenance port
# directly (NOT through lg_agent). The guard can't block it, so it must detect and restore.
echo "\$ POST (attacker) http://$M/maint/setpoint?c=110"
curl -s -X POST "http://$M/maint/setpoint?c=110"; echo; echo
sleep 2
echo "--- audit log"; curl -s "http://$H/api/state" | tr ',' '\n' | grep -A0 'Z ' | head -8
