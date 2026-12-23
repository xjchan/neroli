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
# Env: GAME, DRIVER (NEROLI_DRIVER override), WAIT (seconds).
#      NEROLI_CORE_CANDIDATE, NEROLI_READ_CLEAR_WRITTEN, VKTEST_FRAMES,
#      NEROLI_TARGET_SCALE_CAP, NEROLI_LATE_GPU_COMPLETION,
#      VK_KMS_TRACE / VK_KMS_TRACE_FROM, NEROLI_LOAD_STATE, PAD_MODE / PAD_SECONDS
#      and QUIT_MODE are forwarded to the app.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.5.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
GAME=${GAME:-/data/roms/3ds/mario land.dec.3ds}
WAIT=${WAIT:-120}
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -o ServerAliveInterval=30 -o ServerAliveCountMax=10 -i $KEY"
SCP="scp -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -o ServerAliveInterval=30 -o ServerAliveCountMax=10 -i $KEY"
VERSION=$($SSH "$DEVICE" 'cat /data/banana/neroli/current 2>/dev/null' || true)
[ -n "${VERSION:-}" ] || { echo "app not installed" >&2; exit 1; }
LOG="$ROOT/artifacts/launcher-$VERSION-$(date +%Y%m%d-%H%M%S).log"
PAD=$ROOT/build/bench/uinput_pad
if [ -x "$PAD" ]; then
    $SCP "$PAD" "$DEVICE:/tmp/uinput_pad"
    $SSH "$DEVICE" 'chmod +x /tmp/uinput_pad'
fi

shq() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\''/g")"; }
# Several core flags are tested with getenv(...) != nullptr, so an empty value
# still switches them on.  Only forward them when a value was really asked for.
EXTRA=""
for name in NEROLI_HITCHES NEROLI_TARGET_SCALE_CAP NEROLI_LATE_GPU_COMPLETION NEROLI_DRAW_AUDIT NEROLI_WORK_RULES_LOG NEROLI_READBACK_LOG NEROLI_EYE_EXPLAIN NEROLI_KEEP_REPEATED_EYE NEROLI_DMA_NOWAIT NEROLI_DECODER_PROFILE NEROLI_READBACK_DUMP AZAHAR_VK_LATE_DEPTH; do
    eval "value=\${$name:-}"
    [ -n "$value" ] && EXTRA="$EXTRA $name=$(shq "$value")"
done
REMOTE="GAME=$(shq "$GAME") VERSION=$(shq "$VERSION") WAIT=$(shq "$WAIT") DRIVER=$(shq "${DRIVER:-}") NEROLI_VERBOSE=$(shq "${NEROLI_VERBOSE:-}") QUIT_MODE=$(shq "${QUIT_MODE:-}") VK_KMS_DUMP=$(shq "${VK_KMS_DUMP:-}") VK_KMS_DUMP_AT=$(shq "${VK_KMS_DUMP_AT:-}") NEROLI_CORE_CANDIDATE=$(shq "${NEROLI_CORE_CANDIDATE:-}") NEROLI_READ_CLEAR_WRITTEN=$(shq "${NEROLI_READ_CLEAR_WRITTEN:-}") VKTEST_FRAMES=$(shq "${VKTEST_FRAMES:-}") VK_KMS_TRACE=$(shq "${VK_KMS_TRACE:-}") VK_KMS_TRACE_FROM=$(shq "${VK_KMS_TRACE_FROM:-}") NEROLI_LOAD_STATE=$(shq "${NEROLI_LOAD_STATE:-}")$EXTRA PAD_MODE=$(shq "${PAD_MODE:-}") PAD_SECONDS=$(shq "${PAD_SECONDS:-45}") sh -s"
$SSH "$DEVICE" "$REMOTE" <<'EOF' | tee "$LOG"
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

VERSION=$(cat /data/banana/neroli/current)
cp /etc/inittab /tmp/neroli-inittab 2>/dev/null || true
sed -i 's|^::respawn:/usr/bin/banana-ui-session|#::respawn:/usr/bin/banana-ui-session|' /tmp/neroli-inittab 2>/dev/null || true
mount --bind /tmp/neroli-inittab /etc/inittab 2>/dev/null && { kill -HUP 1; sleep 1; }
pkill2 '^/usr/bin/banana-ui'
sleep 1

export NEROLI_VERBOSE=${NEROLI_VERBOSE:-}
[ -n "$DRIVER" ] && export NEROLI_DRIVER="$DRIVER"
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
if [ -n "${PAD_MODE:-}" ] && [ -z "${VK_KMS_INPUT:-}" ]; then
    rm -f /tmp/pad-node.txt
    /tmp/uinput_pad "$PAD_SECONDS" "$PAD_MODE" > /tmp/pad-node.txt 2>/tmp/pad-err.txt &
    i=0
    while [ ! -s /tmp/pad-node.txt ] && [ "$i" -lt 20 ]; do sleep 1; i=$((i + 1)); done
    if [ -s /tmp/pad-node.txt ]; then
        VK_KMS_INPUT=$(cat /tmp/pad-node.txt)
        export VK_KMS_INPUT
        echo "input pad: $VK_KMS_INPUT (mode $PAD_MODE for ${PAD_SECONDS}s)"
    fi
fi
/data/banana/neroli/neroli-3ds "$GAME" &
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
ls -l /data/banana/neroli /data/banana/neroli/runtime/"$VERSION" 2>&1
echo "--- tile"
ls -l /data/store/tiles 2>&1; cat /data/store/tiles/gamelist.xml 2>&1
echo "--- log tail"
f=$(ls -t /data/banana/neroli/userdata/logs/run-*.log 2>/dev/null | head -1)
[ -n "$f" ] && tail -40 "$f" 2>&1
echo "--- modules"
lsmod | grep -E 'panfrost|mali' || true
echo "--- kms/master after exit"
cat /sys/kernel/debug/dri/0/clients 2>/dev/null || true
EOF
echo "log: $LOG"
