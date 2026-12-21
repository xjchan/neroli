#!/bin/sh
# Build dist/neroli-<version>-source.tar.gz: the corresponding source for the
# GPL/LGPL components shipped in the app package, plus the frontend, app,
# patches and license notices.
#
# The source tree is large (the vendored core externals); the archive is meant
# to be published next to dist/neroli-<version>-bananaos-aarch64.tar.gz.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VERSION=$(cat "$ROOT/app/runtime/VERSION")
NAME=${NAME:-neroli}
CORE=$ROOT/third_party/azahar
MALI_SRC=${MALI_SRC:-$ROOT/.work/mali-kbase/src/mali_kbase}
MALI_REV=39da994bb6fc8819e5e8c1873907dd21d17e53c1
STAGE=$ROOT/dist/source-$VERSION
TAR=$ROOT/dist/$NAME-$VERSION-source.tar.gz

[ -f "$CORE/CMakeLists.txt" ] || {
    echo "core source missing or submodule not initialized: $CORE" >&2; exit 1; }
CORE_REV=$(git -C "$CORE" rev-parse HEAD 2>/dev/null || echo unknown)
[ -d "$MALI_SRC/.git" ] || { echo "Mali kernel driver source missing: $MALI_SRC" >&2; exit 1; }
[ "$(git -C "$MALI_SRC" rev-parse HEAD)" = "$MALI_REV" ] || {
    echo "Mali kernel driver source is not Rocknix $MALI_REV: $MALI_SRC" >&2; exit 1; }
[ -f "$ROOT/THIRD_PARTY_NOTICES.md" ] || { echo "notices missing" >&2; exit 1; }

rm -rf "$STAGE"
mkdir -p "$STAGE/core" "$STAGE/frontend" "$STAGE/mali-kbase"

# The Mali kernel driver source named by the app's self-built module.  The
# patches and kernel configs are in patches/mali-kbase/.
git -C "$MALI_SRC" archive "$MALI_REV" | tar -C "$STAGE/mali-kbase" -xf -

# The core source, including externals and the patches applied to it.
tar -C "$CORE" \
    --exclude=.git --exclude=build --exclude='*.o' --exclude='*.a' \
    --exclude='*.so' --exclude='*.so.*' \
    -cf - . | tar -C "$STAGE/core" -xf -

# The frontend sources and the generated glyph tables.
for f in vk_kms.c vktest_vk.c vkprobe.c uinput_pad.c uinput_touch.c \
         drmmaster_test.c tabs.c evabs.c evtouch.c drmmodes.c \
         font8x8.h ui_font.h aarch64-workspace.cmake \
         cmake-toolchain.cmake cross.ini; do
    [ -f "$ROOT/output/vulkan-feasibility/$f" ] && \
        cp "$ROOT/output/vulkan-feasibility/$f" "$STAGE/frontend/"
done
cp -R "$ROOT/output/vulkan-feasibility/libretro" "$STAGE/frontend/"

cp -R "$ROOT/app" "$ROOT/assets" "$ROOT/scripts" "$ROOT/patches" "$ROOT/docs" "$ROOT/store" \
      "$ROOT/LICENSES" "$STAGE/"
# The core is already packaged as core/; only the Mali hook belongs here.
mkdir -p "$STAGE/third_party"
cp -R "$ROOT/third_party/mali-hook" "$STAGE/third_party/"
find "$STAGE" -type d -name __pycache__ -prune -exec rm -rf {} +
find "$STAGE" -type f -name '*.pyc' -delete
cp "$ROOT/README.md" "$ROOT/README.zh-CN.md" "$ROOT/WORKSPACE.md" \
   "$ROOT/STATUS.md" "$ROOT/THIRD_PARTY_NOTICES.md" "$STAGE/"

cat > "$STAGE/README-SOURCE.md" <<EOF
# Neroli $VERSION - source

Corresponding source for \`$NAME-$VERSION-bananaos-aarch64.tar.gz\`.

- \`core/\` - Neroli's Azahar core fork (branch \`neroli/rt10\`, commit
  \`$CORE_REV\`), the source of \`neroli_vk.so\`.  Its submodule sources are
  included in the tree.  \`patches/\` documents some of the core changes, but
  \`core/\` itself is the authoritative source.
- \`frontend/\` - \`vk_kms.c\` and the other frontend sources and glyph tables.
- \`mali-kbase/\` - Rocknix mali_kbase kernel-driver source at commit
  \`39da994bb6fc8819e5e8c1873907dd21d17e53c1\`.  Its Rocknix RK3566 and local
  runtime-PM-disable patches, plus the BananaOS kernel configs, are in
  \`patches/mali-kbase/\`.  Built by \`scripts/build-mali-kbase.sh\`; see
  \`docs/mali-kbase.md\`.
- \`app/\`, \`assets/\`, \`store/\`, \`scripts/\`, \`patches/\` - launcher, installer,
  icon sources, Store entry, build and packaging
  scripts, and the driver/core patches.
- \`third_party/mali-hook/\` - Rockchip GPL-2.0-or-later source for the
  \`libmali-hook.so.1\` redistributed in the binary package.  The ARM
  \`libmali.so.1\` and wrapper libraries themselves are proprietary binaries
  under the Mali EULA; their licence texts are in \`LICENSES/proprietary/\`.
- \`THIRD_PARTY_NOTICES.md\`, \`LICENSES/\` - component and license notices.

The kernel itself (Linux 7.2.7-banana) is supplied by the operating system
and is not part of this app source archive; \`patches/mali-kbase/config/\` has
the config fragments used.

The release binaries are built with an aarch64 Buildroot toolchain; the
toolchain itself is not part of this source archive.  See
\`THIRD_PARTY_NOTICES.md\` for the components and their licenses.
EOF

tar -C "$STAGE" -czf "$TAR" .
(cd "$ROOT/dist" && sha256sum "$(basename "$TAR")" > "$(basename "$TAR").sha256")
rm -rf "$STAGE"
echo "source package: $TAR"
ls -lh "$TAR"
