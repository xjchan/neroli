#!/bin/sh
# Install the current release package on the handheld and run its installer.
#
#   scripts/install-dev.sh [--with-driver]
#
# The package is copied to /tmp and installed with its own installer into
# /data/banana/azahar (tiles under /data/store/tiles, the menu's Apps shelf).
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VERSION=$(cat "$ROOT/app/runtime/VERSION")
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
TAR="$ROOT/dist/azahar-$VERSION-bananaos-aarch64.tar.gz"
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -i $KEY"

[ -f "$TAR" ] || sh "$ROOT/scripts/make-package.sh" "$@"
$SSH "$DEVICE" 'rm -rf /tmp/azahar-pkg; mkdir -p /tmp/azahar-pkg'
$SSH "$DEVICE" 'tar -xzf - -C /tmp/azahar-pkg' < "$TAR"
$SSH "$DEVICE" 'python3 /tmp/azahar-pkg/runtime/'"$VERSION"'/azahar_update.py \
    --setup /tmp/azahar-pkg --dest /data/banana/azahar --tiles /data/store/tiles' |
    tee "$ROOT/artifacts/install-$VERSION.json"
