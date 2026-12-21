#!/bin/sh
# Build the app's release package: dist/neroli-<version>-bananaos-aarch64.tar.gz.
#
# The package has no top folder (the Store's "root": "."): the app's own
# installer (runtime/<version>/neroli_update.py --setup) puts it in place.
#
#   scripts/make-package.sh
#
# The runtime carries everything the app needs on the GPU:
#   - the self-built Mali kernel module (artifacts/mali-kbase/..., or
#     MALI_KBASE=...), in runtime/<version>/mali_kbase.ko;
#   - the ARM Mali userspace driver (libmali, the Vulkan ICD stub, Vulkan
#     loader, EGL/GBM wrappers and the libmali hook), in runtime/<version>/lib.
#
# MALI_LIB overrides the userspace driver input directory (default
# output/vendor-gpu/mali/lib).  The Mali userspace driver is proprietary and
# redistributed under ARM's EULA; the hook source and the notices travel with
# the package/source archive.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VERSION=$(cat "$ROOT/app/runtime/VERSION")
NAME=${NAME:-neroli}
BUILD=${BUILD:-$ROOT/build}
CORE=${CORE:-$ROOT/output/vulkan-feasibility/deploy/lib/neroli_vk.so}
MALI_KBASE=${MALI_KBASE:-$ROOT/artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.no-runtime-pm.ko}
MALI_LIB=${MALI_LIB:-$ROOT/output/vendor-gpu/mali/lib}
MALI_LIBS='mali.json libvulkan.so.1 libMaliVulkan.so.1 libmali.so.1 libmali-hook.so.1 libEGL.so.1 libgbm.so.1 libGLESv1_CM.so.1 libGLESv2.so.2'

if [ "$#" -ne 0 ]; then
    echo "usage: $0" >&2
    exit 2
fi

[ -x "$BUILD/vk_kms" ] || sh "$ROOT/scripts/build-native.sh"
[ -f "$CORE" ] || { echo "core missing: $CORE" >&2; exit 1; }
[ -f "$MALI_KBASE" ] || {
    echo "self-built Mali kernel module missing: $MALI_KBASE" >&2
    echo "build it with scripts/build-mali-kbase.sh first" >&2
    exit 1
}
for lib in $MALI_LIBS; do
    [ -f "$MALI_LIB/$lib" ] || {
        echo "Mali userspace driver missing: $MALI_LIB/$lib" >&2
        echo "set MALI_LIB to the directory with mali.json and the libmali libraries" >&2
        exit 1
    }
done
[ -x "$ROOT/app/runtime/run.py" ] || chmod +x "$ROOT/app/runtime/run.py" "$ROOT/app/runtime/neroli_update.py"

STAGE="$ROOT/dist/$NAME-$VERSION"
rm -rf "$STAGE"
mkdir -p "$STAGE/runtime/$VERSION/assets" "$STAGE/runtime/$VERSION/lib"
cp "$ROOT/app/runtime/VERSION" "$STAGE/VERSION"
cp "$ROOT/app/runtime/VERSION" "$STAGE/runtime/$VERSION/VERSION"
cp "$ROOT/app/runtime/run.py" "$ROOT/app/runtime/compat.py" \
   "$ROOT/app/runtime/neroli_update.py" "$ROOT/app/runtime/neroli-icons.py" \
   "$STAGE/runtime/$VERSION/"
chmod 755 "$STAGE/runtime/$VERSION/neroli-icons.py"
cp "$ROOT/app/runtime/assets/icon.png" "$ROOT/app/runtime/assets/screen.png" \
   "$ROOT/app/runtime/assets/box.png" "$ROOT/app/runtime/assets/tile.png" \
   "$STAGE/runtime/$VERSION/assets/"
cp "$BUILD/vk_kms" "$STAGE/runtime/$VERSION/neroli"
cp "$CORE" "$STAGE/runtime/$VERSION/neroli_vk.so"
cp "$MALI_KBASE" "$STAGE/runtime/$VERSION/mali_kbase.ko"
for lib in $MALI_LIBS; do
    cp "$MALI_LIB/$lib" "$STAGE/runtime/$VERSION/lib/$lib"
done
printf '%s\n' \
    "ARM Mali userspace driver (libmali) for Mali-G52 / BananaOS 7.2.7-banana." \
    "Validated set: ROCKNIX libmali 20261101/RK3566 g29p1 (as shipped in" \
    "EasyCast 0.3.1), plus the Vulkan/EGL/GBM wrapper libraries and the" \
    "Rocknix libmali hook." \
    "Licences: licenses/proprietary/Mali-EULA.txt," \
    "licenses/proprietary/EasyCast-THIRD-PARTY.txt and THIRD_PARTY_NOTICES.md." \
    "The libmali-hook source is in the source archive under third_party/mali-hook/." \
    > "$STAGE/runtime/$VERSION/lib/PROVENANCE.txt"

# The GPL/LGPL and other notices travel with the binary; the full texts are in
# the package too, not only in the source archive.
cp "$ROOT/THIRD_PARTY_NOTICES.md" "$STAGE/"
cp "$ROOT/THIRD_PARTY_NOTICES.md" "$STAGE/runtime/$VERSION/"
mkdir -p "$STAGE/runtime/$VERSION/licenses"
cp -R "$ROOT/LICENSES/." "$STAGE/runtime/$VERSION/licenses/"
printf '%s\n' \
    "Corresponding source for this build:" \
    "  dist/$NAME-$VERSION-source.tar.gz" \
    "(made by scripts/make-source-package.sh; keep it next to this package)." \
    "The GPL/LGPL components are listed in THIRD_PARTY_NOTICES.md." \
    > "$STAGE/runtime/$VERSION/SOURCE_OFFER.txt"
cp "$STAGE/runtime/$VERSION/SOURCE_OFFER.txt" "$STAGE/"

TAR="$ROOT/dist/$NAME-$VERSION-bananaos-aarch64.tar.gz"
tar -C "$STAGE" -czf "$TAR" .
(cd "$ROOT/dist" && sha256sum "$(basename "$TAR")" > "$(basename "$TAR").sha256")
rm -rf "$STAGE"
echo "package: $TAR"
ls -l "$TAR"
tar -tzf "$TAR" | sed -n 1,20p
