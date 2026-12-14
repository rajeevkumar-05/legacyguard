#!/bin/sh
# Start LegacyGuard on the QNX 8.0 target. Run as root on the target.
#
#   ./run-qnx.sh            guarded (LegacyGuard in front of the device)
#   ./run-qnx.sh unprotected  no guard: how legacy sites are wired today
#   ./run-qnx.sh stop
#
# LINK=fifo ./run-qnx.sh    use a FIFO pair if pseudo-terminals are unavailable
#
# A REAL device (codelab step 17): its profile says "# sim: none" and names the serial
# port in a "# link:" line, e.g.  # link: serial:/dev/ser1:9600:8N1
# (DEVICE_LINK=serial:... overrides it). No simulator is started, the port is given to
# the guard alone (owner uid 1001, mode 0600), and "unprotected" mode is refused.
DIR=$(cd "$(dirname "$0")/.." && pwd)
BIN=${BIN:-$DIR/bin}
WEB=${WEB:-$DIR/web}
# Device profile: CONF=$DIR/config/platelet.conf ./run-qnx.sh  protects the platelet
# incubator instead of the plasma freezer, with the same binaries.
CONF=${CONF:-$DIR/config/plasma.conf}
# the profile's "# sim:" line says which simulated device to start
SIM=$(sed -n 's/^# sim: //p' "$CONF" | head -1)
ACCESS=${ACCESS:-$DIR/config/access.conf}
LINK=${LINK:-pty}
if [ "$LINK" = fifo ]; then SPEC=fifo:/tmp/lg/serial0; else SPEC=pty:/tmp/lg/serial0; fi
DEVICE_LINK=${DEVICE_LINK:-$(sed -n 's/^# link: //p' "$CONF" | head -1)}
REAL=0
if [ "$SIM" = none ]; then
    REAL=1
    case "$DEVICE_LINK" in
        serial:/*) SPEC=$DEVICE_LINK ;;
        *) echo "run-qnx.sh: '# sim: none' needs a '# link: serial:/dev/serN[:baud[:format]]' line in $CONF"; exit 1 ;;
    esac
    PORT=$(echo "$DEVICE_LINK" | sed 's/^serial://; s/:.*//')
elif [ -n "$DEVICE_LINK" ]; then
    echo "run-qnx.sh: $CONF names a real device link but no '# sim: none' line; refusing to guess"; exit 1
fi

# When QNX security policies are in use (image built with mkqnximage --secpol=open
# or --secpol=secure), start every LegacyGuard process with its own security type,
# so the policy can say exactly what each may do (see config/legacyguard.secpol).
if [ -e /proc/boot/secpol.bin ] || [ -e /dev/secpolgenerate ] || [ -e /data/var/secpol ]; then
    T_LEGACY="on -T lg_legacy_t"; T_GUARD="on -T lg_guard_t"; T_AGENT="on -T lg_agent_t"
    T_PLUGIN="on -T lg_plugin_alarm_t"; T_CSV="on -T lg_plugin_csv_t"
else
    T_LEGACY=""; T_GUARD=""; T_AGENT=""; T_PLUGIN=""; T_CSV=""
fi

lg_stop() {
    for p in lg_plugin_csv lg_plugin_alarm lg_agent lg_guard lg_legacy; do slay -f $p >/dev/null 2>&1; done
    sleep 1
}

lg_stop
[ "$1" = stop ] && exit 0
rm -rf /tmp/lg && mkdir -p /tmp/lg

if [ $REAL = 1 ]; then
    [ "$1" = unprotected ] && { echo "run-qnx.sh: unprotected mode is only for the simulator, never a real device"; exit 1; }
    echo "== REAL device on $PORT (no simulator): giving the port to the guard alone"
    # Plain image: file permissions keep every other process off the port. On a secured
    # image even root may not change the owner; there the security policy does that job
    # (the agent and plugins have no rule to reach the serial driver).
    if ! { chown 1001 "$PORT" && chmod 600 "$PORT"; } 2>/dev/null; then
        if [ -n "$T_GUARD" ]; then
            echo "   (owner unchanged: on this secured image the security policy protects the port)"
        else
            echo "run-qnx.sh: cannot give $PORT to the guard (uid 1001, mode 0600)"; exit 1
        fi
    fi
    ls -lL "$PORT"
else
    echo "== starting simulated legacy device controller"
    $T_LEGACY "$BIN/lg_legacy" --link "$LINK" $SIM > /tmp/lg-legacy.log 2>&1 &
    sleep 1
fi

if [ "$1" = unprotected ]; then
    echo "== UNPROTECTED: agent writes straight to the device (no LegacyGuard)"
    $T_AGENT "$BIN/lg_agent" --web "$WEB" --profile "$CONF" --unsafe-direct "$SPEC" > /tmp/lg-agent.log 2>&1 &
else
    echo "== starting lg_guard (uid 1001), lg_agent (uid 1002), plugin lg_plugin_alarm (uid 1003)"
    $T_GUARD "$BIN/lg_guard" --link "$SPEC" --envelope "$CONF" --access "$ACCESS" > /tmp/lg-guard.log 2>&1 &
    sleep 1
    $T_AGENT "$BIN/lg_agent" --web "$WEB" --profile "$CONF" --link "$SPEC" > /tmp/lg-agent.log 2>&1 &
    $T_PLUGIN "$BIN/lg_plugin_alarm" > /tmp/lg-plugin-alarm.log 2>&1 &
    if [ -x "$BIN/lg_plugin_csv" ]; then
        $T_CSV "$BIN/lg_plugin_csv" > /tmp/lg-plugin-csv.log 2>&1 < /dev/null &
    fi
fi
sleep 1

echo "== processes (pid, thread, name, uid, priority+policy, state):"
pidin -F '%a %b %N %U %p %J' 2>/dev/null | grep -E 'pid|lg_'
echo "== device link ownership:"
ls -lL /tmp/lg/serial0* 2>/dev/null
[ -n "$T_GUARD" ] && { echo "== security types:"; pidin -f an_ 2>/dev/null | grep -E 'lg_|type'; }
echo "== QNX message-passing name registered by the guard:"
ls -l /dev/name/local/ 2>/dev/null | grep legacyguard
echo
echo "Dashboard: http://<target-ip>:8080/   logs: /tmp/lg-*.log   audit: /tmp/lg/audit.log"
