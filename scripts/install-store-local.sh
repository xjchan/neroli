#!/bin/sh
# Put the Neroli entry and media into the handheld's local Store catalog.
#
#   sh scripts/make-store-entry.py --local
#   sh scripts/install-store-local.sh
#
# For a network test use --base-url http://<PC>:8000 with a server on the
# bundle, then pass BUNDLE=dist/store-url.  The Store itself still fetches its
# catalog from its configured URL; this script is for a local/cached catalog
# test and always backs up the previous catalog.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
DEVICE=${DEVICE:-root@192.168.1.121}
KEY=${KEY:-$HOME/.ssh/id_ed25519}
BUNDLE=${BUNDLE:-$ROOT/dist/store-local}
VERSION=$(cat "$ROOT/app/runtime/VERSION")
SSH="ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -i $KEY"

[ -f "$BUNDLE/catalog-entry.json" ] || { echo "missing $BUNDLE/catalog-entry.json" >&2; exit 1; }
PKG=$(ls "$BUNDLE"/neroli-"$VERSION"-bananaos-aarch64.tar.gz 2>/dev/null | head -1)
[ -n "$PKG" ] || { echo "missing package in $BUNDLE" >&2; exit 1; }

echo "== backing up the device's catalog"
$SSH "$DEVICE" 'cp -f /data/store/data/catalog.json /data/store/data/catalog.json.neroli-backup 2>/dev/null || true'

echo "== copying entry, media and package"
$SSH "$DEVICE" 'mkdir -p /data/store/data/apps /data/store/data/media/neroli'
tar -C "$BUNDLE" -czf - apps/neroli | $SSH "$DEVICE" 'tar -xzf - -C /data/store/data'
$SSH "$DEVICE" 'cp -f /data/store/data/apps/neroli/icon.png /data/store/data/media/neroli/icon.png; cp -f /data/store/data/apps/neroli/screen.png /data/store/data/media/neroli/shot.png'
$SSH "$DEVICE" "cat > /data/store/data/$(basename "$PKG")" < "$PKG"
$SSH "$DEVICE" 'cat > /data/store/data/neroli-entry.json' < "$BUNDLE/catalog-entry.json"

echo "== merging the entry into /data/store/data/catalog.json"
$SSH "$DEVICE" 'python3 -' <<'PY'
import json
from pathlib import Path
cat_path = Path('/data/store/data/catalog.json')
entry_path = Path('/data/store/data/neroli-entry.json')
cat = json.loads(cat_path.read_text())
entry = json.loads(entry_path.read_text())
apps = [a for a in cat.get('apps', []) if a.get('id') != entry['id']]
apps.append(entry)
cat['apps'] = apps
cat_path.write_text(json.dumps(cat, ensure_ascii=False, indent=1) + '\n')
print('catalog apps:', len(apps), 'neroli:', entry['id'])
PY

echo "== done; open the Store and refresh. Backup: /data/store/data/catalog.json.neroli-backup"
