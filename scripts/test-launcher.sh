#!/bin/sh
# Run the installed app's launcher on the handheld and collect its log.
#
# busybox init respawns /usr/bin/banana-ui-session as soon as the menu exits,
# and while the menu runs it holds DRM master, which vk_kms needs; for this test
# its inittab line is commented out through a bind mount (the root is read-only)
# and the menu is stopped.  A reboot also restores it.  BananaOS itself lets the
# menu go before it starts an app (ui/src/kms.cpp), so this only stands in for
# the menu's hand-over.
#
#   DEVICE=... scripts/test-launcher.sh [extra args for run.py]
#
# Env: GAME, DRIVER (AZAHAR_DRIVER override), WAIT (seconds).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
GAME=${GAME:-/data/roms/3ds/mario land.dec.3ds}
WAIT=${WAIT:-120}
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -i $KEY"
VERSION=$($SSH "$DEVICE" 'cat /data/banana/azahar/current 2>/dev/null' || true)
[ -n "${VERSION:-}" ] || { echo "app not installed" >&2; exit 1; }
LOG="$ROOT/artifacts/launcher-$VERSION-$(date +%Y%m%d-%H%M%S).log"

shq() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\''/g")"; }
REMOTE="GAME=$(shq "$GAME") VERSION=$(shq "$VERSION") WAIT=$(shq "$WAIT") DRIVER=$(shq "${DRIVER:-}") AZAHAR_VERBOSE=$(shq "${AZAHAR_VERBOSE:-}") QUIT_MODE=$(shq "${QUIT_MODE:-}") sh -s"
$SSH "$DEVICE" "$REMOTE" <<'EOF' | tee "$LOG"
set -u
pkill2() { for p in $(pgrep -f "$1" 2>/dev/null); do kill -9 "$p" 2>/dev/null; done; }
menu_resume() {
    umount /etc/inittab 2>/dev/null && { kill -HUP 1; sleep 1; }
    pgrep -f '^/usr/bin/banana-ui' >/dev/null || (nohup banana-ui --panels-on </dev/null >/dev/null 2>&1 &)
}
restore() {
    pkill2 '^python3 /data/banana/azahar'
    pkill2 '^/data/banana/azahar/runtime'
    pkill2 '^/tmp/uinput_pad'
    i=0
    while [ "$i" -lt 20 ] && [ -e /sys/module/mali_kbase ]; do rmmod mali_kbase 2>/dev/null; sleep .25; i=$((i + 1)); done
    modprobe -r panfrost 2>/dev/null
    modprobe panfrost 2>/dev/null
    menu_resume
}
trap restore EXIT INT TERM

VERSION=$(cat /data/banana/azahar/current)
cp /etc/inittab /tmp/azahar-inittab 2>/dev/null || true
sed -i 's|^::respawn:/usr/bin/banana-ui-session|#::respawn:/usr/bin/banana-ui-session|' /tmp/azahar-inittab 2>/dev/null || true
mount --bind /tmp/azahar-inittab /etc/inittab 2>/dev/null && { kill -HUP 1; sleep 1; }
pkill2 '^/usr/bin/banana-ui'
sleep 1

export AZAHAR_VERBOSE=${AZAHAR_VERBOSE:-}
[ -n "$DRIVER" ] && export AZAHAR_DRIVER="$DRIVER"
if [ -n "${QUIT_MODE:-}" ]; then
    rm -f /tmp/pad-node.txt
    /tmp/uinput_pad 20 menu > /tmp/pad-node.txt 2>/tmp/pad-err.txt &
    i=0
    while [ ! -s /tmp/pad-node.txt ] && [ "$i" -lt 20 ]; do sleep 1; i=$((i + 1)); done
    if [ -s /tmp/pad-node.txt ]; then
        VK_KMS_INPUT=$(cat /tmp/pad-node.txt)
        export VK_KMS_INPUT
        echo "input pad: $VK_KMS_INPUT (Menu quits after ~13 s)"
    fi
fi
/data/banana/azahar/azahar-3ds "$GAME" &
APP=$!
i=0
while [ "$i" -lt "$WAIT" ] && kill -0 "$APP" 2>/dev/null; do sleep 1; i=$((i + 1)); done
if kill -0 "$APP" 2>/dev/null; then
    echo "run.py still running after ${WAIT}s"
    kill -9 "$APP" 2>/dev/null
    RC=timeout
else
    wait "$APP"; RC=$?
fi
echo "shelf launcher exit=$RC"
echo "--- installed tree"
ls -l /data/banana/azahar /data/banana/azahar/runtime/"$VERSION" 2>&1
echo "--- tile"
ls -l /data/store/tiles/azahar 2>&1; cat /data/store/tiles/azahar/gamelist.xml 2>&1
echo "--- log tail"
f=$(ls -t /data/banana/azahar/userdata/logs/run-*.log 2>/dev/null | head -1)
[ -n "$f" ] && tail -40 "$f" 2>&1
echo "--- modules"
lsmod | grep -E 'panfrost|mali' || true
echo "--- kms/master after exit"
cat /sys/kernel/debug/dri/0/clients 2>/dev/null || true
EOF
echo "log: $LOG"
