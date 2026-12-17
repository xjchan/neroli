#!/bin/sh
# Run on the device (as root): stop the menu, take the GPU away from Panfrost,
# load the app's bundled Mali driver and run vk_kms with the Azahar Vulkan core
# on the two panels.  Writes the run log to /tmp/neroli-vk_kms.log and restores
# Panfrost and the menu on the way out.
#
# busybox init respawns /usr/bin/banana-ui-session as soon as the menu exits, so
# for the duration of the test its inittab line is commented out through a bind
# mount (the root is read-only).  A reboot also restores it.
#
#   ssh ... 'FRAMES=150 sh -s' < scripts/run-kms.sh
#
# Env: FRAMES (300), DRIVER (the installed app runtime),
#      RUN (/data/peel/vulkan), GAME (mario 3D Land), WAIT (90),
#      VK_KMS_DUMP (/tmp/frame), VK_KMS_DUMP_AT (120).
set -u

FRAMES=${FRAMES:-300}
APP=${APP:-/data/banana/neroli}
V=$(cat "$APP/current" 2>/dev/null || true)
RUNTIME=${RUNTIME:-$APP/runtime/$V}
DRIVER=${DRIVER:-$RUNTIME}
RUN=${RUN:-/data/peel/vulkan}
GAME=${GAME:-/data/roms/3ds/mario land.dec.3ds}
LOG=${LOG:-/tmp/neroli-vk_kms.log}
WAIT=${WAIT:-90}

pkill2() { for p in $(pgrep -f "$1" 2>/dev/null); do kill -9 "$p" 2>/dev/null; done; }

menu_suspend() {
    cp /etc/inittab /tmp/neroli-inittab 2>/dev/null || return 0
    sed -i 's|^::respawn:/usr/bin/banana-ui-session|#::respawn:/usr/bin/banana-ui-session|' \
        /tmp/neroli-inittab
    mount --bind /tmp/neroli-inittab /etc/inittab 2>/dev/null || return 0
    kill -HUP 1
    sleep 1
}

menu_resume() {
    umount /etc/inittab 2>/dev/null && { kill -HUP 1; sleep 1; }
    if ! pgrep -f '^/usr/bin/banana-ui' >/dev/null; then
        nohup banana-ui --panels-on </dev/null >/dev/null 2>&1 &
    fi
}

restore() {
    pkill2 '^./bin/vk_kms'
    pkill2 '^/tmp/uinput_pad'
    i=0
    while [ "$i" -lt 20 ] && [ -e /sys/module/mali_kbase ]; do rmmod mali_kbase 2>/dev/null; sleep .25; i=$((i + 1)); done
    modprobe panfrost 2>/dev/null
    menu_resume
}
trap restore EXIT INT TERM

menu_suspend
pkill2 '^/usr/bin/banana-ui'
sleep 1
modprobe -r panfrost 2>/dev/null
insmod "$DRIVER/mali_kbase.ko" || { echo "insmod failed" >&2; exit 1; }
[ -c /dev/mali0 ] || { echo "/dev/mali0 missing" >&2; exit 1; }

cd "$RUN" || exit 1
export LD_LIBRARY_PATH="$DRIVER/lib:$RUN/lib"
export VK_ICD_FILENAMES="$DRIVER/lib/mali.json"
export VK_DRIVER_FILES="$DRIVER/lib/mali.json"
export NEROLI_CORE="$RUN/lib/neroli_vk.so"
export NEROLI_NO_SMALL_DRAW_HASH=1
export VKTEST_FRAMES="$FRAMES"
export VK_KMS=1
if [ -n "${UINPUT_SECS:-}" ]; then
    rm -f /tmp/pad-node.txt
    /tmp/uinput_pad "$UINPUT_SECS" "${PADSEQ:-}" > /tmp/pad-node.txt 2>/tmp/pad-err.txt &
    PAD=$!
    i=0
    while [ ! -s /tmp/pad-node.txt ] && [ "$i" -lt 40 ]; do sleep 1; i=$((i + 1)); done
    if [ -s /tmp/pad-node.txt ]; then
        VK_KMS_INPUT=$(cat /tmp/pad-node.txt)
        export VK_KMS_INPUT
        echo "input pad: $VK_KMS_INPUT"
    else
        echo "uinput pad failed: $(cat /tmp/pad-err.txt 2>/dev/null)" >&2
    fi
fi
: > "$LOG"
if [ -n "${NO_GAME:-}" ]; then
    ./bin/vk_kms > "$LOG" 2>&1 &
else
    ./bin/vk_kms "$GAME" > "$LOG" 2>&1 &
fi
PID=$!
echo "pid=$PID frames=$FRAMES"
if [ -n "${AUDIO_CHECK:-}" ]; then
    sleep 4
    for f in /proc/asound/card*/pcm*p/sub*/status /proc/asound/card*/pcm*p/sub*/hw_params; do
        [ -f "$f" ] || continue
        echo "--- $f"
        cat "$f"
    done
fi

i=0
while [ "$i" -lt "$WAIT" ] && kill -0 "$PID" 2>/dev/null; do
    sleep 1
    i=$((i + 1))
done

if kill -0 "$PID" 2>/dev/null; then
    echo "=== still alive after ${WAIT}s (hang)"
    for t in /proc/$PID/task/*; do
        [ -d "$t" ] || continue
        printf '%s tid=%s wchan=%s\n' "$(cat "$t/comm" 2>/dev/null)" "${t##*/}" \
            "$(cat "$t/wchan" 2>/dev/null)"
    done
    kill -9 "$PID" 2>/dev/null
else
    wait "$PID"
    echo "=== exited rc=$?"
fi

echo "=== log"
cat "$LOG"
echo "=== dmesg"
dmesg | tail -40
