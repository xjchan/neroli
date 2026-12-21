#!/bin/sh
# Build vk_kms in this workspace.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TC="$ROOT/output/vulkan-feasibility/toolchain/bin/aarch64-buildroot-linux-gnu-"
VK="$ROOT/output/vulkan-feasibility"
mkdir -p "$ROOT/build"
"${TC}gcc" -O2 -o "$ROOT/build/vk_kms" "$VK/vk_kms.c" \
    -I"$VK/libretro" -I"$VK/staging/usr/include" -I"$VK/staging/usr/include/libdrm" \
    -L"$VK/staging/usr/lib" -lvulkan -ldrm -lasound -ldl -lpthread -lm
echo "built $ROOT/build/vk_kms"
