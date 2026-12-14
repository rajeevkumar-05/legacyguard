#!/bin/bash
# One command to bring the whole demo up from WSL2 Ubuntu (24.04) on Windows:
#   boots the QNX 8.0 QEMU image (if not running), starts LegacyGuard on it,
#   and forwards the dashboard (8080) and the device's maintenance port (5020)
#   to localhost, so a Windows browser can open http://localhost:8080/
#
#   ./scripts/wsl-up.sh              guarded mode
#   ./scripts/wsl-up.sh unprotected  "no guard" comparison mode
#   ./scripts/wsl-up.sh down         stop the tunnels and the VM
#
# Assumes: SDP 8.0 at ~/qnx800, image built with mkqnximage in ~/qnx-target
# (see docs/QNX_SETUP.md), LegacyGuard deployed with scripts/deploy.sh.
set -u
SDP=${SDP:-$HOME/qnx800}
IMG=${IMG:-$HOME/qnx-target}
DEST=${DEST:-/data/legacyguard}
# The VM is local and gets a new host key whenever the image is rebuilt.
SSHOPT="-o BatchMode=yes -o ConnectTimeout=5 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR"

source "$SDP/qnxsdp-env.sh" >/dev/null
cd "$IMG" || { echo "no image dir $IMG"; exit 1; }

pkill -f "ssh .*-L 8080:127.0.0.1:8080" 2>/dev/null
if [ "${1:-}" = down ]; then
    mkqnximage --stop
    exit 0
fi

if ! pgrep -f "qemu-system-x86_64.*$IMG/output\|qemu-system-x86_64.*output/disk-qemu" >/dev/null; then
    echo "== booting QNX 8.0 (QEMU, headless)"
    # setsid + nohup: keep QEMU alive after this shell (and its wsl.exe session) exits
    setsid nohup mkqnximage --run=-h --noprompt >/tmp/lg-qemu-run.log 2>&1 < /dev/null &
fi

MAC=$(grep -o 'mac=[0-9a-f:]*' output/build/qemu_options 2>/dev/null | head -1 | cut -d= -f2)
echo -n "== waiting for the target"
IP=""
for _ in $(seq 1 60); do
    # DHCP leases for our MAC, newest first. There can be several: rebuilding the image, or
    # switching between images that share a MAC, gives a new lease, so try each one.
    for c in $(grep -B1 -i "${MAC:-52:54}" /var/lib/libvirt/dnsmasq/virbr0.status 2>/dev/null | grep -o '192[0-9.]*' | tac); do
        if ssh $SSHOPT root@"$c" true 2>/dev/null; then IP=$c; break; fi
    done
    [ -n "$IP" ] && break
    echo -n "."; sleep 2
done
echo
[ -z "$IP" ] && { echo "target did not come up; see $IMG/output/qemu.out"; exit 1; }
echo "== target is $IP"

if ! ssh $SSHOPT root@"$IP" "test -x $DEST/bin/lg_guard && sh $DEST/scripts/run-qnx.sh ${1:-}"; then
    echo "LegacyGuard is not deployed on $IP (rebuilding the image wipes /data)."
    echo "Deploy it first:  TARGET=root@$IP ./scripts/deploy.sh   then run this script again."
    exit 1
fi
if ! ssh $SSHOPT root@"$IP" "pidin -F '%N' | grep -q lg_agent"; then
    echo "lg_agent is not running on $IP: see /tmp/lg-*.log on the target."
    exit 1
fi

setsid nohup ssh $SSHOPT -o ExitOnForwardFailure=yes -o ServerAliveInterval=15 -N \
    -L 8080:127.0.0.1:8080 -L 5020:127.0.0.1:5020 root@"$IP" >/tmp/lg-tunnel.log 2>&1 < /dev/null &
sleep 2
echo
echo "Open in Windows:  http://localhost:8080/"
echo "Target shell:     ssh root@$IP"
