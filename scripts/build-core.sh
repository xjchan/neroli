#!/bin/sh
# Build the Vulkan libretro core from the pinned Azahar fork in third_party/azahar
# with the copied aarch64 toolchain, and install it as deploy/lib/neroli_vk.so.
#
# The core source is the neroli/rt10 branch of the Azahar fork (a submodule; see
# WORKSPACE.md).  Its local changes are commits in that repository.  The host
# CMake and its libraries are the copy under output/vulkan-feasibility/hostroot;
# CMAKE and HOST_LIBS can point at another one.  The toolchain file is
# output/vulkan-feasibility/aarch64-workspace.cmake; everything the build reads
# is inside this workspace.
#
#   scripts/build-core.sh          # LTO release build, about 16 minutes with JOBS=12
#   LTO=0 scripts/build-core.sh    # non-LTO build in build/core
#   LTO=1 DEPLOY=0 scripts/build-core.sh   # LTO build without deploying
#
# LTO is the default (-DENABLE_LTO=ON) and builds in build/core-lto; LTO=0 builds
# the non-LTO core in build/core.  Everything else is the same source, toolchain
# and -mcpu=cortex-a55.  DEPLOY=0 keeps the binary out of deploy/.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SRC=${CORE_SRC:-$ROOT/third_party/azahar}
LTO=${LTO:-1}
case "$LTO" in
    1|ON|on|true|TRUE) LTO_CMAKE=ON ;;
    *) LTO_CMAKE=OFF ;;
esac
if [ -z "${BUILD:-}" ]; then
    if [ "$LTO_CMAKE" = ON ]; then BUILD=$ROOT/build/core-lto; else BUILD=$ROOT/build/core; fi
fi
DEPLOY=${DEPLOY:-1}
CMAKE=${CMAKE:-$ROOT/output/vulkan-feasibility/hostroot/usr/bin/cmake}
HOST_LIBS=${HOST_LIBS:-$ROOT/output/vulkan-feasibility/hostroot/usr/lib}
TOOLCHAIN=$ROOT/output/vulkan-feasibility/aarch64-workspace.cmake
JOBS=${JOBS:-12}
[ -x "$CMAKE" ] || { echo "cmake not found: set CMAKE" >&2; exit 1; }
[ -f "$TOOLCHAIN" ] || { echo "toolchain file missing: $TOOLCHAIN" >&2; exit 1; }
[ -f "$SRC/CMakeLists.txt" ] || {
    echo "core source missing: $SRC (run git submodule update --init --recursive)" >&2
    exit 1
}
if [ -f "$BUILD/CMakeCache.txt" ] &&
   ! grep -Fqx "CMAKE_HOME_DIRECTORY:INTERNAL=$SRC" "$BUILD/CMakeCache.txt"; then
    echo "$BUILD has a CMake cache for another source tree; remove it or set BUILD" >&2
    exit 1
fi
mkdir -p "$BUILD"
LD_LIBRARY_PATH=$HOST_LIBS "$CMAKE" -G Ninja -S "$SRC" -B "$BUILD" \
    -DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-mcpu=cortex-a55 -DCMAKE_CXX_FLAGS=-mcpu=cortex-a55 \
    -DENABLE_ASM=ON -DENABLE_BUILTIN_KEYBLOB=OFF -DENABLE_CCACHE=OFF -DENABLE_CTEST=OFF \
    -DENABLE_CUBEB=OFF -DENABLE_DEVELOPER_OPTIONS=OFF -DENABLE_DISCORD_RPC=OFF -DENABLE_FFMPEG=OFF \
    -DENABLE_FREECAM=OFF -DENABLE_GDBSTUB=OFF -DENABLE_LIBRETRO=ON -DENABLE_LIBUSB=OFF -DENABLE_LTO=$LTO_CMAKE \
    -DENABLE_MICROPROFILE=OFF -DENABLE_NATIVE_OPTIMIZATION=OFF -DENABLE_NC=OFF -DENABLE_OPENAL=OFF \
    -DENABLE_OPENGL=ON -DENABLE_PROFILING=OFF -DENABLE_QT=OFF -DENABLE_QT_TRANSLATION=ON \
    -DENABLE_QT_UPDATE_CHECKER=OFF -DENABLE_ROOM=OFF -DENABLE_ROOM_STANDALONE=OFF -DENABLE_SCRIPTING=OFF \
    -DENABLE_SDL2=OFF -DENABLE_SOFTWARE_RENDERER=ON -DENABLE_SSE42=ON -DENABLE_TESTS=OFF \
    -DENABLE_VULKAN=ON -DENABLE_WEB_SERVICE=OFF -DLIBRETRO_GLES=ON \
    -DSHADER_CACHE_VERSION_PIN=b82e1fb660199119d9179f90487cd2f9 \
    -DUSE_SYSTEM_VULKAN_HEADERS=OFF -DENABLE_SPIRV=ON -DENABLE_OPT=ON -DENABLE_PCH=ON \
    -DENABLE_EXCEPTIONS=OFF -DENABLE_RTTI=OFF
LD_LIBRARY_PATH=$HOST_LIBS ninja -C "$BUILD" -j"$JOBS" azahar_libretro
if [ "$DEPLOY" = 1 ]; then
    cp "$BUILD/bin/Release/azahar_libretro.so" "$ROOT/output/vulkan-feasibility/deploy/lib/neroli_vk.so"
    echo "built $BUILD/bin/Release/azahar_libretro.so -> deploy/lib/neroli_vk.so"
else
    echo "built $BUILD/bin/Release/azahar_libretro.so (deploy not updated)"
fi
