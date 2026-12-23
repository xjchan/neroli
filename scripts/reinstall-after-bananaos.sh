#!/bin/sh
# Reinstall Neroli after BananaOS itself was reinstalled.
#
#   scripts/reinstall-after-bananaos.sh [--restore DIR] [--test]
#
# It waits for the handheld, checks that the package's self-built Mali kernel
# module matches the new kernel, builds the package (which now carries both the
# kernel module and the Mali userspace driver), installs it, and restores a
# backed-up userdata/{config,save,system}.
#
# If BananaOS changed the kernel, build a matching module first with
# scripts/build-mali-kbase.sh; the package's ARM userspace libmali is bundled
# and does not come from EasyCast.
#
# --restore DIR   a directory with neroli-userdata.tar.gz (e.g.
#                 artifacts/backup-20261209); the saves and settings go back
#                 under /data/banana/neroli/userdata
# --test          run scripts/test-launcher.sh afterwards (a game must be on the
#                 card; GAME= names it)
#
# Env: DEVICE (root@192.168.5.121), KEY, MALI_KBASE (the self-built module),
#      MALI_LIB (the Mali userspace driver input), GAME (for --test).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.5.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
MALI_KBASE=${MALI_KBASE:-$ROOT/artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.no-runtime-pm.ko}
RESTORE=
TEST=
while [ $# -gt 0 ]; do
    case "$1" in
    --restore) RESTORE=$2; shift 2 ;;
    --test) TEST=1; shift ;;
    *) echo "usage: $0 [--restore DIR] [--test]" >&2; exit 2 ;;
    esac
done
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=5 -i $KEY"

echo "waiting for $DEVICE ..."
i=0
until $SSH "$DEVICE" true 2>/dev/null; do
    i=$((i + 1))
    [ "$i" -lt 360 ] || { echo "device not online: check the IP and that the SSH key is authorised on the card" >&2; exit 1; }
    sleep 5
done
KERNEL=$($SSH "$DEVICE" 'uname -r')
VERSION=$($SSH "$DEVICE" 'cat /etc/banana/version 2>/dev/null || true')
echo "online: BananaOS $VERSION, kernel $KERNEL"

[ -f "$MALI_KBASE" ] || {
    echo "self-built Mali kernel module missing: $MALI_KBASE" >&2
    echo "build it with scripts/build-mali-kbase.sh first" >&2
    exit 1
}
BUILT_FOR=$(python3 - "$MALI_KBASE" <<'MOD'
import re, sys
data = open(sys.argv[1], 'rb').read()
match = re.search(rb'\bvermagic=([^\0]+)', data)
print(match[1].decode().split()[0] if match else '?')
MOD
)
if [ "$BUILT_FOR" != "$KERNEL" ]; then
    echo "the packaged Mali module is for $BUILT_FOR, this kernel is $KERNEL" >&2
    echo "build a matching module with scripts/build-mali-kbase.sh, then rerun" >&2
    exit 1
fi

MALI_KBASE="$MALI_KBASE" sh "$ROOT/scripts/make-package.sh"
DEVICE=$DEVICE KEY=$KEY sh "$ROOT/scripts/install-dev.sh"

if [ -n "$RESTORE" ]; then
    BACKUP=
    for name in neroli-userdata.tar.gz azahar-userdata.tar.gz; do
        [ -f "$RESTORE/$name" ] && { BACKUP=$RESTORE/$name; break; }
    done
    [ -n "$BACKUP" ] || { echo "no userdata backup in $RESTORE" >&2; exit 1; }
    echo "restoring saves and settings from $BACKUP"
    $SSH "$DEVICE" 'mkdir -p /data/banana/neroli/userdata'
    $SSH "$DEVICE" 'tar -xzf - -C /data/banana/neroli' < "$BACKUP"
fi

echo "== installed"
$SSH "$DEVICE" 'cat /data/banana/neroli/current; cat /data/banana/systems.conf; ls /data/store/tiles/neroli 2>/dev/null'
$SSH "$DEVICE" 'python3 /data/banana/neroli/runtime/$(cat /data/banana/neroli/current)/run.py --check'

if [ -n "$TEST" ]; then
    GAME=${GAME:-} DEVICE=$DEVICE KEY=$KEY sh "$ROOT/scripts/test-launcher.sh"
fi
echo "done"
