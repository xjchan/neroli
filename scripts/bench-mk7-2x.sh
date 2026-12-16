#!/bin/sh
# Reproducible Mario Kart 7 2x/2x baseline for the Stage 0 diagnostics.
#
# The core and frontend must be built first:
#   sh scripts/build-native.sh
#   sh scripts/build-core.sh
#
#   DEVICE=root@192.168.1.121 sh scripts/bench-mk7-2x.sh
#
# Env: RUNS (3), FRAMES (1800), TRACE_FROM (1200), GAME, CORE, FRONTEND.
# The device is left with its original neroli.conf, Panfrost and menu.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
GAME=${GAME:-/data/roms/3ds/Mario Kart 7-decrypted.cci}
RUNS=${RUNS:-3}
TOP=${TOP:-2}
BOT=${BOT:-2}
FRAMES=${FRAMES:-3000}
TRACE_FROM=${TRACE_FROM:-2400}
DUMP_AT=${DUMP_AT:-2900}
STATE_CACHE=${STATE_CACHE:-0}
DRAW_AUDIT=${DRAW_AUDIT:-0}
WORK_LOG=${WORK_LOG:-0}
READBACK_LOG=${READBACK_LOG:-0}
SNAPSHOT=${SNAPSHOT:-0}
QUEUE=${QUEUE:-0}
DECODER=${DECODER:-0}
PAD_MODE=${PAD_MODE:-}
LOAD_STATE=${LOAD_STATE:-}
PAD_SECONDS=${PAD_SECONDS:-45}
CORE=${CORE:-$ROOT/build/core/bin/Release/azahar_libretro.so}
FRONTEND=${FRONTEND:-$ROOT/build/vk_kms}
PAD=${PAD:-$ROOT/build/bench/uinput_pad}
STAMP=$(date +%Y%m%d-%H%M%S)
OUT=$ROOT/artifacts/bench-mk7-2x-$STAMP
mkdir -p "$OUT"
printf "top=%s bot=%s frames=%s trace_from=%s\n" "$TOP" "$BOT" "$FRAMES" "$TRACE_FROM" > "$OUT/meta.txt"

[ -f "$CORE" ] || { echo "core not found: $CORE (run scripts/build-core.sh)" >&2; exit 1; }
[ -f "$FRONTEND" ] || { echo "frontend not found: $FRONTEND (run scripts/build-native.sh)" >&2; exit 1; }
if [ ! -x "$PAD" ] || [ "$ROOT/output/vulkan-feasibility/uinput_pad.c" -nt "$PAD" ]; then
    mkdir -p "$(dirname "$PAD")"
    "$ROOT/output/vulkan-feasibility/toolchain/bin/aarch64-buildroot-linux-gnu-gcc" \
        -O2 -o "$PAD" "$ROOT/output/vulkan-feasibility/uinput_pad.c"
fi

SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -o ServerAliveInterval=30 -o ServerAliveCountMax=10 -i $KEY"
SCP="scp -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -o ServerAliveInterval=30 -o ServerAliveCountMax=10 -i $KEY"
shq() { printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"; }

echo "copying core/frontend/pad to $DEVICE ..."
$SCP "$CORE" "$DEVICE:/tmp/neroli_vk_bench.so"
$SCP "$FRONTEND" "$DEVICE:/tmp/neroli_bench"
$SCP "$PAD" "$DEVICE:/tmp/neroli_pad"
$SSH "$DEVICE" "chmod +x /tmp/neroli_bench /tmp/neroli_pad"

for run in $(seq 1 "$RUNS"); do
    echo "=== run $run/$RUNS"
    $SSH "$DEVICE" \
        "GAME=$(shq "$GAME") RUNNO=$run TOP=$TOP BOT=$BOT FRAMES=$FRAMES TRACE_FROM=$TRACE_FROM DUMP_AT=$DUMP_AT STATE_CACHE=$STATE_CACHE DRAW_AUDIT=$DRAW_AUDIT WORK_LOG=$WORK_LOG READBACK_LOG=$READBACK_LOG SNAPSHOT=$SNAPSHOT QUEUE=$QUEUE DECODER=$DECODER PAD_MODE=$PAD_MODE LOAD_STATE=$LOAD_STATE PAD_SECONDS=$PAD_SECONDS AZAHAR_DISABLE_NCE=$(shq "${AZAHAR_DISABLE_NCE:-}") AZAHAR_WAIT_TRACE=$(shq "${AZAHAR_WAIT_TRACE:-}") AZAHAR_VK_READ_BESIDE=$(shq "${AZAHAR_VK_READ_BESIDE:-}") NEROLI_KEEP_REPEATED_EYE=$(shq "${NEROLI_KEEP_REPEATED_EYE:-}") NEROLI_PIPELINE_WORKERS=$(shq "${NEROLI_PIPELINE_WORKERS:-}") NEROLI_PIPELINE_URGENT_WORKERS=$(shq "${NEROLI_PIPELINE_URGENT_WORKERS:-}") NEROLI_PIN_THREADS=$(shq "${NEROLI_PIN_THREADS:-}") AZAHAR_VK_LATE_DEPTH=$(shq "${AZAHAR_VK_LATE_DEPTH:-}") NEROLI_HAZARD_LOG=$(shq "${NEROLI_HAZARD_LOG:-}") NEROLI_HAZARD_ADDR=$(shq "${NEROLI_HAZARD_ADDR:-}") NEROLI_READ_CLEAR_WRITTEN=$(shq "${NEROLI_READ_CLEAR_WRITTEN:-}") sh -s" \
        > "$OUT/run-$run.log" <<'EOF'
set -u
DRIVER=/data/banana/easycast/runtime/0.3.1
RUN=/data/banana/neroli/runtime/0.1.0
CONF=/tmp/neroli-bench.conf
TAG=mk7-bench-$RUNNO
cp /data/banana/neroli/userdata/config/neroli.conf /tmp/neroli-bench.orig 2>/dev/null || true
cp /tmp/neroli-bench.orig "$CONF"
sed -i "s/^citra_resolution_factor *=.*/citra_resolution_factor = $TOP/; s/^citra_bottom_resolution_factor *=.*/citra_bottom_resolution_factor = $BOT/; s/^app_show_fps *=.*/app_show_fps = off/; s/^citra_texture_filter *=.*/citra_texture_filter = none/; s/^app_low_latency *=.*/app_low_latency = off/; s/^citra_cpu_clock_percentage *=.*/citra_cpu_clock_percentage = 100/" "$CONF"

CLOCK_PID=
restore() {
    [ -n "$CLOCK_PID" ] && kill "$CLOCK_PID" 2>/dev/null || true
    pkill -f '/tmp/neroli_bench' 2>/dev/null || true
    pkill -f '/tmp/neroli_pad' 2>/dev/null || true
    rmmod mali_kbase 2>/dev/null || true
    modprobe panfrost 2>/dev/null || true
    umount /etc/inittab 2>/dev/null || true
    kill -HUP 1 2>/dev/null || true
    sleep 1
    pgrep -f '^/usr/bin/banana-ui' >/dev/null || (nohup banana-ui --panels-on </dev/null >/dev/null 2>&1 &)
    cp /tmp/neroli-bench.orig /data/banana/neroli/userdata/config/neroli.conf 2>/dev/null || true
    echo 200000000 > /sys/class/devfreq/fde60000.gpu/min_freq 2>/dev/null || true
    echo 800000000 > /sys/class/devfreq/fde60000.gpu/max_freq 2>/dev/null || true
    banana-perf ui 2>/dev/null || true
}
trap restore EXIT INT TERM

pkill -f '^/usr/bin/banana-ui' 2>/dev/null || true
cp /etc/inittab /tmp/neroli-bench-inittab 2>/dev/null || true
sed -i 's|^::respawn:/usr/bin/banana-ui-session|#::respawn:/usr/bin/banana-ui-session|' /tmp/neroli-bench-inittab
mount --bind /tmp/neroli-bench-inittab /etc/inittab 2>/dev/null || true
kill -HUP 1 2>/dev/null || true
sleep 1
rm -f /tmp/neroli-bench-pad.txt
/tmp/neroli_pad $PAD_SECONDS $PAD_MODE > /tmp/neroli-bench-pad.txt 2>/tmp/neroli-bench-pad.err &
i=0; while [ ! -s /tmp/neroli-bench-pad.txt ] && [ $i -lt 20 ]; do sleep 1; i=$((i+1)); done
PADNODE=$(cat /tmp/neroli-bench-pad.txt)
echo "pad=$PADNODE"
rmmod panfrost 2>/dev/null || true
insmod "$DRIVER/mali_kbase.ko" || exit 1
# The GPU devfreq node can appear slightly after /dev/mali0; wait for it and
# verify the performance governor actually took.
for i in $(seq 1 20); do [ -e /sys/class/devfreq/fde60000.gpu/governor ] && break; sleep 0.1; done
banana-perf performance 2>/dev/null || true
echo 800000000 > /sys/class/devfreq/fde60000.gpu/max_freq 2>/dev/null || true
echo 800000000 > /sys/class/devfreq/fde60000.gpu/min_freq 2>/dev/null || true
for i in $(seq 1 20); do
    [ "$(cat /sys/class/devfreq/fde60000.gpu/governor 2>/dev/null)" = performance ] && break
    banana-perf performance 2>/dev/null || true
    sleep 0.1
done
echo "gpu governor=$(cat /sys/class/devfreq/fde60000.gpu/governor 2>/dev/null) cur=$(cat /sys/class/devfreq/fde60000.gpu/cur_freq 2>/dev/null) min=$(cat /sys/class/devfreq/fde60000.gpu/min_freq 2>/dev/null) max=$(cat /sys/class/devfreq/fde60000.gpu/max_freq 2>/dev/null)"

export LD_LIBRARY_PATH="$DRIVER/lib:$RUN/lib"
export VK_ICD_FILENAMES="$DRIVER/lib/mali.json"
export VK_DRIVER_FILES="$DRIVER/lib/mali.json"
export AZAHAR_DISABLE_NCE="${AZAHAR_DISABLE_NCE:-}"
export AZAHAR_WAIT_TRACE="${AZAHAR_WAIT_TRACE:-}"
export AZAHAR_VK_READ_BESIDE="${AZAHAR_VK_READ_BESIDE:-}"
export NEROLI_KEEP_REPEATED_EYE="${NEROLI_KEEP_REPEATED_EYE:-}"
export NEROLI_PIPELINE_WORKERS="${NEROLI_PIPELINE_WORKERS:-}"
export NEROLI_PIPELINE_URGENT_WORKERS="${NEROLI_PIPELINE_URGENT_WORKERS:-}"
export NEROLI_PIN_THREADS="${NEROLI_PIN_THREADS:-}"
export AZAHAR_VK_LATE_DEPTH="${AZAHAR_VK_LATE_DEPTH:-}"
export NEROLI_HAZARD_LOG="${NEROLI_HAZARD_LOG:-}"
export NEROLI_HAZARD_ADDR="${NEROLI_HAZARD_ADDR:-}"
export NEROLI_READ_CLEAR_WRITTEN="${NEROLI_READ_CLEAR_WRITTEN:-}"
export NEROLI_CORE=/tmp/neroli_vk_bench.so
export NEROLI_CONFIG="$CONF"
export NEROLI_SYSTEM=/data/banana/neroli/userdata/system
export NEROLI_SAVE=/data/banana/neroli/userdata/save
export NEROLI_STATES=/data/banana/neroli/userdata/states
export NEROLI_SKIP_VK_TEARDOWN=1
export HOME=/data/banana/neroli/userdata/home
export XDG_CONFIG_HOME=/data/banana/neroli/userdata/config
export XDG_DATA_HOME=/data/banana/neroli/userdata/data
export VK_KMS=1
export VK_KMS_STATS=1
export VK_KMS_TRACE=1
export VK_KMS_TRACE_FROM="$TRACE_FROM"
export NEROLI_HITCHES=1
export VK_KMS_INPUT="$PADNODE"
[ "${STATE_CACHE:-0}" = 1 ] && export NEROLI_PICA_STATE_CACHE=1
[ "${DRAW_AUDIT:-0}" = 1 ] && export NEROLI_DRAW_AUDIT=1
[ "${WORK_LOG:-0}" = 1 ] && export NEROLI_WORK_RULES_LOG=1
[ "${READBACK_LOG:-0}" = 1 ] && export NEROLI_READBACK_LOG=1
[ "${SNAPSHOT:-0}" = 1 ] && export NEROLI_DRAW_SNAPSHOT=1
[ "${QUEUE:-0}" = 1 ] && export NEROLI_RENDER_QUEUE=1
[ "${DECODER:-0}" = 1 ] && export NEROLI_GPU_DECODER=1
[ -n "${LOAD_STATE:-}" ] && export NEROLI_LOAD_STATE="$LOAD_STATE"
export VK_KMS_DUMP=/tmp/bench-frame
export VK_KMS_DUMP_AT="$DUMP_AT"
export VKTEST_FRAMES="$FRAMES"
: > /tmp/neroli-bench-clock.log
( for i in $(seq 1 1100); do
    sleep 2
    pid=$(pgrep -f '^/tmp/neroli_bench' 2>/dev/null | head -1)
    rss=0
    [ -n "$pid" ] && rss=$(awk '/VmRSS:/{print $2}' /proc/$pid/status 2>/dev/null || true)
    echo "t=$((i*2)) cpu=$(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq 2>/dev/null) gpu=$(cat /sys/class/devfreq/fde60000.gpu/cur_freq 2>/dev/null) gpuMax=$(cat /sys/class/devfreq/fde60000.gpu/max_freq 2>/dev/null) gpuMin=$(cat /sys/class/devfreq/fde60000.gpu/min_freq 2>/dev/null) gpuGov=$(cat /sys/class/devfreq/fde60000.gpu/governor 2>/dev/null) cpuT=$(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null) gpuT=$(cat /sys/class/thermal/thermal_zone1/temp 2>/dev/null) rss=${rss:-0}" >> /tmp/neroli-bench-clock.log
  done ) & CLOCK_PID=$!
cd "$RUN"
/tmp/neroli_bench "$GAME" > "/tmp/$TAG.log" 2>&1
echo "rc=$?"
kill "$CLOCK_PID" 2>/dev/null || true
CLOCK_PID=
echo "--- clocks"
cat /tmp/neroli-bench-clock.log 2>/dev/null || true
echo "--- dumps"
ls -l /tmp/bench-frame-panel*.raw 2>/dev/null || true
cat "/tmp/$TAG.log"
EOF
done

python3 "$ROOT/scripts/bench-mk7-2x-report.py" "$OUT"/run-*.log > "$OUT/report.md"
echo "report: $OUT/report.md"
cat "$OUT/report.md"
