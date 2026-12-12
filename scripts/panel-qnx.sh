#!/bin/sh
# The on-site panel (simulated): run ON THE QNX TARGET, standing in for a button
# on the guard box next to the freezer. It talks to lg_guard directly, never
# through the network-facing agent.
#   sh panel-qnx.sh status|confirm [C]|cancel
DIR=$(cd "$(dirname "$0")/.." && pwd)
if [ -e /proc/boot/secpol.bin ] || [ -e /dev/secpolgenerate ] || [ -e /data/var/secpol ]; then
    exec on -T lg_panel_t "$DIR/bin/lg_panel" "${1:-status}" ${2:+"$2"}
fi
exec "$DIR/bin/lg_panel" "${1:-status}" ${2:+"$2"}
