#!/bin/sh
# Build the app's release package: dist/neroli-<version>-bananaos-aarch64.tar.gz.
#
# The package has no top folder (the Store's "root": "."): the app's own
# installer (runtime/<version>/neroli_update.py --setup) puts it in place.
#
#   scripts/make-package.sh [--with-driver]
#
# A self-built Mali kernel module (artifacts/mali-kbase/mali_kbase...ko, or
# MALI_KBASE=...) is required and placed in runtime/<version>/mali_kbase.ko.
# The launcher prefers that module and still borrows the userspace libmali
# from EasyCast.
#
# --with-driver additionally bundles EasyCast's Mali kernel module and libmali
# ICD (ARM's EULA applies, so it is for testing only).
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VERSION=$(cat "$ROOT/app/runtime/VERSION")
NAME=${NAME:-neroli}
BUILD=${BUILD:-$ROOT/build}
CORE=${CORE:-$ROOT/output/vulkan-feasibility/deploy/lib/neroli_vk.so}
DRIVER=${DRIVER:-$ROOT/output/vendor-gpu/easycast/runtime/0.3.1}
MALI_KBASE=${MALI_KBASE:-$ROOT/artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.no-runtime-pm.ko}
WITH_DRIVER=
for arg in "$@"; do
    case "$arg" in
    --with-driver) WITH_DRIVER=1 ;;
    *) echo "usage: $0 [--with-driver]" >&2; exit 2 ;;
    esac
done

[ -x "$BUILD/vk_kms" ] || sh "$ROOT/scripts/build-native.sh"
[ -f "$CORE" ] || { echo "core missing: $CORE" >&2; exit 1; }
[ -x "$ROOT/app/runtime/run.py" ] || chmod +x "$ROOT/app/runtime/run.py" "$ROOT/app/runtime/neroli_update.py"

STAGE="$ROOT/dist/$NAME-$VERSION"
rm -rf "$STAGE"
mkdir -p "$STAGE/runtime/$VERSION/assets"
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
[ -f "$MALI_KBASE" ] || {
    echo "self-built Mali kernel module missing: $MALI_KBASE" >&2
    echo "build it with scripts/build-mali-kbase.sh first" >&2
    exit 1
}
cp "$MALI_KBASE" "$STAGE/runtime/$VERSION/mali_kbase.ko"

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

if [ -n "$WITH_DRIVER" ]; then
    [ -f "$DRIVER/mali_kbase.ko" ] || { echo "driver missing: $DRIVER" >&2; exit 1; }
    cp "$DRIVER/mali_kbase.ko" "$STAGE/"
    mkdir -p "$STAGE/lib"
    for lib in mali.json libvulkan.so.1 libMaliVulkan.so.1 libmali.so.1 libmali-hook.so.1 \
               libEGL.so.1 libgbm.so.1 libGLESv1_CM.so.1 libGLESv2.so.2; do
        [ -f "$DRIVER/lib/$lib" ] && cp "$DRIVER/lib/$lib" "$STAGE/lib/"
    done
fi

TAR="$ROOT/dist/$NAME-$VERSION-bananaos-aarch64.tar.gz"
tar -C "$STAGE" -czf "$TAR" .
(cd "$ROOT/dist" && sha256sum "$(basename "$TAR")" > "$(basename "$TAR").sha256")
rm -rf "$STAGE"
echo "package: $TAR"
ls -l "$TAR"
tar -tzf "$TAR" | sed -n 1,20p
