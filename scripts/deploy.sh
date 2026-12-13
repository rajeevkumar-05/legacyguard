#!/bin/sh
# Copy the QNX build to the target over SSH.
#   TARGET=root@<qemu-ip> ./scripts/deploy.sh
# (Build first with:  source <sdp>/qnxsdp-env.sh && make)
set -e
TARGET=${TARGET:?set TARGET=user@host of the QNX target}
ARCH=${QNX_ARCH:-x86_64}
DEST=${DEST:-/data/legacyguard}
ssh "$TARGET" "mkdir -p $DEST/bin $DEST/web $DEST/config $DEST/scripts"
scp build/qnx-$ARCH/lg_guard build/qnx-$ARCH/lg_agent build/qnx-$ARCH/lg_legacy build/qnx-$ARCH/lg_plugin_alarm build/qnx-$ARCH/lg_plugin_csv build/qnx-$ARCH/lg_panel "$TARGET:$DEST/bin/"
scp web/index.html "$TARGET:$DEST/web/"
scp config/*.conf "$TARGET:$DEST/config/"
scp scripts/run-qnx.sh scripts/attack-demo.sh scripts/panel-qnx.sh scripts/check-challenge.sh "$TARGET:$DEST/scripts/"
echo "Deployed to $TARGET:$DEST. On the target run:  sh $DEST/scripts/run-qnx.sh"
