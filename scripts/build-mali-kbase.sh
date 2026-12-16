#!/bin/sh
# Build a BananaOS 7.2.7-banana mali_kbase.ko from the Rocknix source.
#
# The kernel side of the Mali driver is the Rocknix mali_kbase tree at commit
# 39da994 (the source EasyCast 0.3.1 names in its GPL notice), with the
# Rocknix RK3566 mali-bifrost patches.  The ARM userspace libmali is a binary
# and is not built here.
#
# This expects a prepared Linux 7.2.7 kernel source and an out-of-tree build
# tree configured as 7.2.7-banana (linux-rocknix.config + linux-banana.fragment).
# The large kernel inputs live under .work/mali-kbase and are not committed.
# See docs/mali-kbase.md.
#
#   sh scripts/build-mali-kbase.sh
#   RUNTIME_PM=0 sh scripts/build-mali-kbase.sh
#
# Inputs (defaults under the repository):
#   KERNEL_SRC    .work/mali-kbase/src/linux-7.2.7
#   KERNEL_BUILD  .work/mali-kbase/build/linux-7.2.7
#   MALI_SRC      .work/mali-kbase/src/mali_kbase
#   PATCHES       patches/mali-kbase
#   TOOLCHAIN     output/vulkan-feasibility/toolchain
#   HOSTROOT      output/vulkan-feasibility/hostroot
#   OUT           artifacts/mali-kbase
#   JOBS          build parallelism (default: number of online CPUs)
#   RUNTIME_PM    0 (default) disable runtime PM; 1 keep it (the runtime-PM-on
#                 build fails probe on this 7.2.7-banana/RK3568 device)
#   REFERENCE     optional EasyCast mali_kbase.ko for an ABI sanity check
#
# Output:
#   artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.ko
#   artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.ko.sha256
#   artifacts/mali-kbase/build-<variant>.log
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KERNEL_SRC=${KERNEL_SRC:-$ROOT/.work/mali-kbase/src/linux-7.2.7}
KERNEL_BUILD=${KERNEL_BUILD:-$ROOT/.work/mali-kbase/build/linux-7.2.7}
MALI_SRC=${MALI_SRC:-$ROOT/.work/mali-kbase/src/mali_kbase}
PATCHES=${PATCHES:-$ROOT/patches/mali-kbase}
TOOLCHAIN=${TOOLCHAIN:-$ROOT/output/vulkan-feasibility/toolchain}
HOSTROOT=${HOSTROOT:-$ROOT/output/vulkan-feasibility/hostroot}
OUT=${OUT:-$ROOT/artifacts/mali-kbase}
JOBS=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
RUNTIME_PM=${RUNTIME_PM:-0}

case "$KERNEL_SRC" in /*) ;; *) KERNEL_SRC="$ROOT/$KERNEL_SRC" ;; esac
case "$KERNEL_BUILD" in /*) ;; *) KERNEL_BUILD="$ROOT/$KERNEL_BUILD" ;; esac
case "$MALI_SRC" in /*) ;; *) MALI_SRC="$ROOT/$MALI_SRC" ;; esac
case "$PATCHES" in /*) ;; *) PATCHES="$ROOT/$PATCHES" ;; esac
case "$TOOLCHAIN" in /*) ;; *) TOOLCHAIN="$ROOT/$TOOLCHAIN" ;; esac
case "$HOSTROOT" in /*) ;; *) HOSTROOT="$ROOT/$HOSTROOT" ;; esac
case "$OUT" in /*) ;; *) OUT="$ROOT/$OUT" ;; esac

die() {
    printf '%s: %s\n' "$0" "$*" >&2
    exit 1
}

[ -f "$KERNEL_SRC/Makefile" ] ||
    die "kernel source missing: $KERNEL_SRC (see docs/mali-kbase.md)"
[ -f "$KERNEL_BUILD/.config" ] ||
    die "kernel build tree not configured: $KERNEL_BUILD"
[ -f "$MALI_SRC/product/kernel/drivers/gpu/arm/midgard/Makefile" ] ||
    die "Rocknix mali_kbase source missing: $MALI_SRC"
grep -Fq 'r54p2-02eac0' "$MALI_SRC/product/kernel/config/cflags.bzl" ||
    die "mali_kbase is not the expected r54p2-02eac0 source: $MALI_SRC"
[ -x "$TOOLCHAIN/bin/aarch64-buildroot-linux-gnu-gcc" ] ||
    die "cross compiler missing under $TOOLCHAIN"

release=$(cat "$KERNEL_BUILD/include/config/kernel.release" 2>/dev/null || true)
[ "$release" = "7.2.7-banana" ] ||
    die "kernel build tree is $release, expected 7.2.7-banana"

if [ -d "$MALI_SRC/.git" ]; then
    head=$(git -C "$MALI_SRC" rev-parse HEAD)
    [ "$head" = "39da994bb6fc8819e5e8c1873907dd21d17e53c1" ] ||
        die "mali_kbase is $head, expected Rocknix 39da994"
else
    echo "note: $MALI_SRC is a source export (no .git); trusting its version marker" >&2
fi

# The out-of-tree build stub holds absolute paths.  Fail loudly rather than
# silently building against another checkout.
grep -Fq "include $KERNEL_SRC/Makefile" "$KERNEL_BUILD/Makefile" ||
    die "kernel build tree was generated for a different source: $KERNEL_BUILD"
grep -Fq "export KBUILD_OUTPUT = $KERNEL_BUILD" "$KERNEL_BUILD/Makefile" ||
    die "kernel build tree has a different output path: $KERNEL_BUILD"
ln -sfn "$KERNEL_SRC" "$KERNEL_BUILD/source"

# Apply the Rocknix Bifrost patches unless the tree already has them.
for patch in "$PATCHES"/mali-bifrost/*.patch; do
    [ -f "$patch" ] || die "missing patch: $patch"
    if git -C "$MALI_SRC" apply --reverse --check "$patch" >/dev/null 2>&1; then
        continue
    fi
    git -C "$MALI_SRC" apply "$patch" ||
        die "could not apply $patch (source is at an unexpected state)"
done

pm_file=product/kernel/drivers/gpu/arm/midgard/backend/gpu/mali_kbase_pm_defs.h
pm_patch="$PATCHES/000-disable-runtime-pm.patch"
[ -f "$pm_patch" ] || die "missing patch: $pm_patch"

# was_off: 0 = runtime PM on, 1 = already off before this run, 2 = turned off
# by this run (restore it on exit).
was_off=0
if git -C "$MALI_SRC" apply --reverse --check "$pm_patch" >/dev/null 2>&1; then
    was_off=1
fi
if [ "$RUNTIME_PM" = "0" ]; then
    if [ "$was_off" = "0" ]; then
        git -C "$MALI_SRC" apply "$pm_patch" ||
            die "could not apply $pm_patch"
        was_off=2
    fi
elif [ "$RUNTIME_PM" = "1" ]; then
    if [ "$was_off" = "1" ]; then
        git -C "$MALI_SRC" checkout -- "$pm_file" ||
            die "could not restore $pm_file"
        was_off=0
    fi
else
    die "RUNTIME_PM must be 0 or 1"
fi
restore_pm() {
    if [ "$was_off" = "2" ]; then
        git -C "$MALI_SRC" checkout -- "$pm_file" || true
    fi
}
trap restore_pm EXIT

# Remove stale objects so a changed kernel/config can never be masked by an
# older .o.  This also works for a source export without .git.
kmd="$MALI_SRC/product/kernel/drivers/gpu/arm/midgard"
find "$kmd" -type f \( -name '*.o' -o -name '*.ko' -o -name '*.cmd' -o \
    -name '.*.cmd' -o -name '*.mod' -o -name '*.mod.c' -o \
    -name 'Module.symvers' -o -name 'modules.order' \) -delete
rm -f "$KERNEL_BUILD/mali_kbase.ko"

variant=runtime-pm
if [ "$RUNTIME_PM" = "0" ]; then
    variant=no-runtime-pm
fi
mkdir -p "$OUT"
log="$OUT/build-$variant.log"

(
    cd "$MALI_SRC/product/kernel/drivers/gpu/arm/midgard"
    PATH="$HOSTROOT/usr/bin:$PATH" make -j"$JOBS" \
        KDIR="$KERNEL_BUILD" ARCH=arm64 \
        CROSS_COMPILE="$TOOLCHAIN/bin/aarch64-buildroot-linux-gnu-" \
        CONFIG_MALI_MIDGARD=m \
        CONFIG_MALI_PLATFORM_NAME=devicetree \
        CONFIG_MALI_REAL_HW=y \
        KBUILD_MODPOST_WARN=1
) >"$log" 2>&1 || {
    tail -30 "$log" >&2
    die "build failed, see $log"
}

ko=
for candidate in \
    "$MALI_SRC/product/kernel/drivers/gpu/arm/midgard/mali_kbase.ko" \
    "$KERNEL_BUILD/mali_kbase.ko"; do
    if [ -f "$candidate" ]; then
        ko=$candidate
        break
    fi
done
[ -n "$ko" ] || die "mali_kbase.ko was not produced"

info=$(modinfo "$ko") || die "modinfo could not read $ko"
version=$(printf '%s\n' "$info" | awk '/^version:/{print $2; exit}')
vermagic=$(printf '%s\n' "$info" | awk '/^vermagic:/{print $2; exit}')
[ "$version" = "r54p2-02eac0" ] ||
    die "unexpected Mali version: $version"
[ "$vermagic" = "7.2.7-banana" ] ||
    die "unexpected vermagic: $vermagic"

# Optional ABI sanity check: the same undefined kernel symbols as EasyCast's
# working module.  This does not prove the probe works, but catches a wrong
# config or source tree before a device test.
if [ "$RUNTIME_PM" = "1" ] && [ -n "${REFERENCE:-}" ] &&
        [ -f "$REFERENCE" ] && command -v readelf >/dev/null 2>&1; then
    ours=$(mktemp)
    ref=$(mktemp)
    trap 'rm -f "$ours" "$ref"; restore_pm' EXIT
    readelf -Ws "$ko" | awk '$7=="UND" && $8!="" {print $8}' | sort -u >"$ours"
    readelf -Ws "$REFERENCE" | awk '$7=="UND" && $8!="" {print $8}' | sort -u >"$ref"
    if ! diff -q "$ours" "$ref" >/dev/null; then
        echo "$0: undefined symbols differ from $REFERENCE" >&2
        diff "$ours" "$ref" | head -20 >&2 || true
        die "ABI check failed"
    fi
    echo "undefined kernel symbols match $(basename "$REFERENCE")"
fi

suffix=
if [ "$RUNTIME_PM" = "0" ]; then
    suffix=.no-runtime-pm
fi
out="$OUT/mali_kbase.$version.$vermagic$suffix.ko"
cp "$ko" "$out"
(
    cd "$OUT"
    sha256sum "$(basename "$out")" >"$(basename "$out").sha256"
)
printf 'built %s\n  version=%s vermagic=%s variant=%s\n' \
    "$out" "$version" "$vermagic" "$variant"
