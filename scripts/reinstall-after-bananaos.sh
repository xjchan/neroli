#!/bin/sh
# Reinstall Neroli after BananaOS itself was reinstalled.
#
#   scripts/reinstall-after-bananaos.sh [--restore DIR] [--test]
#
# It waits for the handheld, makes sure a Mali driver is on the card (EasyCast's
# 0.3.1 runtime from output/vendor-gpu/easycast, copied to
# /data/vendor-gpu/easycast when neither that nor an installed EasyCast is
# there), checks the module's vermagic against the new kernel, builds and
# installs the package, and restores a backed-up userdata/{config,save,system}.
#
# --restore DIR   a directory with neroli-userdata.tar.gz (e.g.
#                 artifacts/backup-20261209); the saves and settings go back
#                 under /data/banana/neroli/userdata
# --test          run scripts/test-launcher.sh afterwards (a game must be on the
#                 card; GAME= names it)
#
# Env: DEVICE (root@192.168.1.121), KEY, DRIVER (the EasyCast runtime),
#      GAME (for --test).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
DRIVER=${DRIVER:-$ROOT/output/vendor-gpu/easycast/runtime/0.3.1}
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

if $SSH "$DEVICE" 'test -f /data/banana/easycast/current'; then
    echo "using the installed EasyCast's driver"
elif $SSH "$DEVICE" 'test -f /data/vendor-gpu/easycast/mali_kbase.ko'; then
    echo "using /data/vendor-gpu/easycast"
else
    echo "copying EasyCast 0.3.1's driver to /data/vendor-gpu/easycast"
    $SSH "$DEVICE" 'mkdir -p /data/vendor-gpu/easycast'
    tar -C "$DRIVER" -cf - mali_kbase.ko lib | $SSH "$DEVICE" 'tar -xf - -C /data/vendor-gpu/easycast'
fi

BUILT_FOR=$(python3 - "$DRIVER/mali_kbase.ko" <<'PY'
import re, sys
data = open(sys.argv[1], 'rb').read()
match = re.search(rb'\bvermagic=([^\0]+)', data)
print(match[1].decode().split()[0] if match else '?')
PY
)
if [ "$BUILT_FOR" != "$KERNEL" ] && ! $SSH "$DEVICE" 'test -f /data/banana/easycast/current'; then
    echo "the bundled Mali module is for $BUILT_FOR, this kernel is $KERNEL" >&2
    echo "the app will refuse to start; an EasyCast release for this kernel is needed" >&2
    exit 1
fi

sh "$ROOT/scripts/make-package.sh"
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
