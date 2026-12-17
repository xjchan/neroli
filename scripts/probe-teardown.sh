#!/bin/sh
# Run on the device (as root): load the app's bundled Mali driver, run the
# Azahar core headless for FRAMES frames, then if the process is still alive
# after WAIT seconds, dump every thread's kernel stack and kill it.  Restores
# Panfrost.
#
#   ssh ... 'sh -s' < scripts/probe-teardown.sh
#
# Env: FRAMES (10), WAIT (12), DRIVER (the installed app runtime),
#      RUN (/data/peel/vulkan), GAME (mario 3D Land).
set -u

FRAMES=${FRAMES:-10}
WAIT=${WAIT:-12}
APP=${APP:-/data/banana/neroli}
V=$(cat "$APP/current" 2>/dev/null || true)
RUNTIME=${RUNTIME:-$APP/runtime/$V}
DRIVER=${DRIVER:-$RUNTIME}
RUN=${RUN:-/data/peel/vulkan}
GAME=${GAME:-/data/roms/3ds/mario land.dec.3ds}
LOG=${LOG:-/tmp/neroli-teardown.log}

pkill2() { for p in $(pgrep -f "$1" 2>/dev/null); do kill -9 "$p" 2>/dev/null; done; }

restore() {
    pkill2 '^./bin/vktest_vk'
    rmmod mali_kbase 2>/dev/null
    modprobe panfrost 2>/dev/null
    if ! pgrep -f '^/usr/bin/banana-ui' >/dev/null; then
        nohup banana-ui --panels-on </dev/null >/dev/null 2>&1 &
    fi
}
trap restore EXIT INT TERM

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
: > "$LOG"
./bin/vktest_vk "$GAME" > "$LOG" 2>&1 &
PID=$!

echo "pid=$PID frames=$FRAMES wait=${WAIT}s"
i=0
while [ "$i" -lt "$WAIT" ] && kill -0 "$PID" 2>/dev/null; do
    sleep 1
    i=$((i + 1))
done

if kill -0 "$PID" 2>/dev/null; then
    echo "=== hang: still alive after ${WAIT}s"
    for t in /proc/$PID/task/*; do
        [ -d "$t" ] || continue
        tid=${t##*/}
        printf '%s tid=%s state=%s wchan=%s\n' \
            "$(cat "$t/comm" 2>/dev/null)" "$tid" \
            "$(awk '{print $3}' "$t/stat" 2>/dev/null)" \
            "$(cat "$t/wchan" 2>/dev/null)"
        cat "$t/stack" 2>/dev/null | sed 's/^/    /'
    done
    echo "=== main syscall: $(cat /proc/$PID/syscall 2>/dev/null)"
    kill -9 "$PID" 2>/dev/null
    sleep 1
    echo "=== killed"
else
    wait "$PID"
    echo "=== exited rc=$?"
fi

echo "=== log tail"
tail -20 "$LOG"
echo "=== mali dmesg"
dmesg | tail -30 | grep -iE 'mali|kbase|fault|ts' || true
