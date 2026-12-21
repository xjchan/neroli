#!/bin/sh
# Start the installed app the way the menu does: through its tile script on the
# Apps shelf, with no game (the frontend's picker chooses one).  A uinput pad
# presses the buttons.  The menu's DRM master is suspended for the test (see
# scripts/test-launcher.sh for why); a reboot also restores it.
#
#   scripts/test-tile.sh [--down]
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
WAIT=${WAIT:-120}
PADSEQ=
[ "${1:-}" = "--down" ] && PADSEQ=down
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -i $KEY"
LOG="$ROOT/artifacts/tile-$(date +%Y%m%d-%H%M%S).log"

$SSH "$DEVICE" "WAIT=$WAIT PADSEQ=$PADSEQ STORE=${STORE:-} VK_KMS_DUMP=${VK_KMS_DUMP:-} sh -s" <<'EOF' | tee "$LOG"
set -u
pkill2() { for p in $(pgrep -f "$1" 2>/dev/null); do kill -9 "$p" 2>/dev/null; done; }
menu_resume() {
    umount /etc/inittab 2>/dev/null && { kill -HUP 1; sleep 1; }
    pgrep -f '^/usr/bin/banana-ui' >/dev/null || (nohup banana-ui --panels-on </dev/null >/dev/null 2>&1 &)
}
restore() {
    pkill2 '^python3 /data/banana/neroli'
    pkill2 '^/data/banana/neroli/runtime'
    pkill2 '^/tmp/uinput_pad'
    i=0
    while [ "$i" -lt 20 ] && [ -e /sys/module/mali_kbase ]; do rmmod mali_kbase 2>/dev/null; sleep .25; i=$((i + 1)); done
    modprobe -r panfrost 2>/dev/null
    modprobe panfrost 2>/dev/null
    menu_resume
}
trap restore EXIT INT TERM

cp /etc/inittab /tmp/neroli-inittab 2>/dev/null || true
sed -i 's|^::respawn:/usr/bin/banana-ui-session|#::respawn:/usr/bin/banana-ui-session|' /tmp/neroli-inittab 2>/dev/null || true
mount --bind /tmp/neroli-inittab /etc/inittab 2>/dev/null && { kill -HUP 1; sleep 1; }
pkill2 '^/usr/bin/banana-ui'
sleep 1

rm -f /tmp/pad-node.txt
/tmp/uinput_pad 10 "$PADSEQ" > /tmp/pad-node.txt 2>/tmp/pad-err.txt &
i=0
while [ ! -s /tmp/pad-node.txt ] && [ "$i" -lt 20 ]; do sleep 1; i=$((i + 1)); done
export VK_KMS_INPUT=$(cat /tmp/pad-node.txt 2>/dev/null)
echo "tile: /data/store/tiles/Neroli.sh (input $VK_KMS_INPUT, store ${STORE:-0})"
if [ "${STORE:-0}" = 1 ]; then
    /usr/libexec/banana/run-store-app /data/store/tiles/Neroli.sh &
else
    /data/store/tiles/Neroli.sh &
fi
APP=$!
i=0
while [ "$i" -lt "$WAIT" ] && kill -0 "$APP" 2>/dev/null; do sleep 1; i=$((i + 1)); done
if kill -0 "$APP" 2>/dev/null; then
    echo "tile still running after ${WAIT}s"
    kill -9 "$APP" 2>/dev/null
    RC=timeout
else
    wait "$APP"; RC=$?
fi
echo "tile exit=$RC"
echo "--- run log"
f=$(ls -t /data/banana/neroli/userdata/logs/run-*.log 2>/dev/null | head -1)
[ -n "$f" ] && cat "$f"
echo "--- frontend log"
f=$(ls -t /data/banana/neroli/userdata/logs/frontend-*.log 2>/dev/null | head -1)
if [ -n "$f" ]; then
    grep -E "KMS:|PICK|AUDIO:|frames=|Loading file|retro_load_game" "$f" | head -20
    echo "($(wc -l < "$f") lines)"
fi
echo "--- modules"
lsmod | grep -E 'panfrost|mali' || true
EOF
echo "log: $LOG"
