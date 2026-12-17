#!/bin/sh
# Run on the device, with the menu stopped and no Peel game running.
set -eu

APP=${APP:-/data/banana/neroli}
V=$(cat "$APP/current" 2>/dev/null || true)
RUNTIME=${RUNTIME:-$APP/runtime/$V}
DRIVER=${1:-${DRIVER:-$RUNTIME}}
LIB="$DRIVER/lib"
CORE=${NEROLI_CORE:-$RUNTIME/neroli_vk.so}
FRONTEND=${VKTEST:-/data/peel/vulkan/bin/vktest_vk}
GAME=${GAME:-/data/roms/3ds/mario land.dec.3ds}

if [ "$(uname -m)" != "aarch64" ]; then
    echo "not aarch64" >&2
    exit 1
fi
if [ ! -f "$DRIVER/mali_kbase.ko" ] || [ ! -f "$LIB/mali.json" ]; then
    echo "driver package missing under $DRIVER" >&2
    exit 1
fi

modprobe -r panfrost 2>/dev/null || true
insmod "$DRIVER/mali_kbase.ko"
trap 'rmmod mali_kbase 2>/dev/null || true; modprobe panfrost 2>/dev/null || true' EXIT

LD_LIBRARY_PATH="$LIB:/data/peel/vulkan/lib" \
VK_ICD_FILENAMES="$LIB/mali.json" \
VK_DRIVER_FILES="$LIB/mali.json" \
NEROLI_CORE="$CORE" \
VKTEST_FRAMES=10 \
NEROLI_NO_SMALL_DRAW_HASH=1 \
"$FRONTEND" "$GAME"
