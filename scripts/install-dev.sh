#!/bin/sh
# Install the current release package on the handheld and run its installer.
#
#   scripts/install-dev.sh
#
# The package is copied to /tmp and installed with its own installer into
# /data/banana/neroli (tiles under /data/store/tiles, the menu's Apps shelf).
# The package carries the Mali kernel module and userspace libmali itself.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VERSION=$(cat "$ROOT/app/runtime/VERSION")
NAME=${NAME:-neroli}
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
TAR="$ROOT/dist/$NAME-$VERSION-bananaos-aarch64.tar.gz"
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -i $KEY"

[ -f "$TAR" ] || sh "$ROOT/scripts/make-package.sh"
$SSH "$DEVICE" 'rm -rf /tmp/neroli-pkg; mkdir -p /tmp/neroli-pkg'
$SSH "$DEVICE" 'tar -xzf - -C /tmp/neroli-pkg' < "$TAR"
$SSH "$DEVICE" 'python3 /tmp/neroli-pkg/runtime/'"$VERSION"'/neroli_update.py \
    --setup /tmp/neroli-pkg --dest /data/banana/neroli --tiles /data/store/tiles' |
    tee "$ROOT/artifacts/install-$VERSION.json"
