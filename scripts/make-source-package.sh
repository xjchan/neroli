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
CORE=$ROOT/output/vulkan-feasibility/peel-build/core-src
STAGE=$ROOT/dist/source-$VERSION
TAR=$ROOT/dist/$NAME-$VERSION-source.tar.gz

[ -d "$CORE" ] || { echo "core source missing: $CORE" >&2; exit 1; }
[ -f "$ROOT/THIRD_PARTY_NOTICES.md" ] || { echo "notices missing" >&2; exit 1; }

rm -rf "$STAGE"
mkdir -p "$STAGE/core" "$STAGE/frontend"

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
find "$STAGE" -type d -name __pycache__ -prune -exec rm -rf {} +
find "$STAGE" -type f -name '*.pyc' -delete
cp "$ROOT/README.md" "$ROOT/WORKSPACE.md" "$ROOT/STATUS.md" \
   "$ROOT/THIRD_PARTY_NOTICES.md" "$STAGE/"

cat > "$STAGE/README-SOURCE.md" <<EOF
# Neroli $VERSION - source

Corresponding source for \`$NAME-$VERSION-bananaos-aarch64.tar.gz\`.

- \`core/\` - Azahar core source (upstream 249b6c58..., with the patches in
  \`patches/\` already applied).
- \`frontend/\` - \`vk_kms.c\` and the other frontend sources and glyph tables.
- \`app/\`, \`assets/\`, \`store/\`, \`scripts/\`, \`patches/\` - launcher, installer,
  icon sources, Store entry, build and packaging
  scripts, and the core patches.
- \`THIRD_PARTY_NOTICES.md\`, \`LICENSES/\` - component and license notices.

The release binaries are built with an aarch64 Buildroot toolchain; the
toolchain itself is not part of this source archive.  See
\`THIRD_PARTY_NOTICES.md\` for the components and their licenses.
EOF

tar -C "$STAGE" -czf "$TAR" .
(cd "$ROOT/dist" && sha256sum "$(basename "$TAR")" > "$(basename "$TAR").sha256")
rm -rf "$STAGE"
echo "source package: $TAR"
ls -lh "$TAR"
