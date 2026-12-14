#!/bin/sh
# Copy the QNX build to the target over SSH.
#   TARGET=root@<qemu-ip> ./scripts/deploy.sh
# (Build first with:  source <sdp>/qnxsdp-env.sh && make)
set -e
TARGET=${TARGET:?set TARGET=user@host of the QNX target}
ARCH=${QNX_ARCH:-x86_64}
DEST=${DEST:-/data/legacyguard}
ssh "$TARGET" "mkdir -p $DEST/bin $DEST/web $DEST/config $DEST/scripts"
# QNX refuses to overwrite a program that is running ("dest open ... Failure"), so stop every
# program we are about to replace. Start LegacyGuard again afterwards with run-qnx.sh.
PROGS=$(cd build/qnx-$ARCH && ls)
ssh "$TARGET" "for p in $(echo $PROGS); do slay -f \$p >/dev/null 2>&1; done; sleep 1; true"
# every program "make" built, including plugins you add yourself (codelab step 11)
scp build/qnx-$ARCH/* "$TARGET:$DEST/bin/"
scp web/index.html "$TARGET:$DEST/web/"
scp config/*.conf "$TARGET:$DEST/config/"
scp scripts/run-qnx.sh scripts/attack-demo.sh scripts/panel-qnx.sh scripts/check-challenge.sh "$TARGET:$DEST/scripts/"
echo "Deployed to $TARGET:$DEST (running LegacyGuard programs were stopped). Start it on the target:  sh $DEST/scripts/run-qnx.sh"
