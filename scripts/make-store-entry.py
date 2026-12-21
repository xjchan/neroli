#!/usr/bin/env python3
"""Build a Store catalog entry and its upload bundle for Neroli.

    python3 scripts/make-store-entry.py --local
    python3 scripts/make-store-entry.py --github OWNER/REPO
    python3 scripts/make-store-entry.py --base-url https://example/neroli

The local mode points the Store at a file:// package under /data/store/data,
for testing on the handheld.  --github fills a GitHub Releases block; its
assets must be uploaded as neroli-<version>-bananaos-aarch64.tar.gz.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ENTRY = ROOT / 'store' / 'catalog-entry.json'
PACKAGE = ROOT / 'dist' / ('neroli-%s-bananaos-aarch64.tar.gz' %
                          (ROOT / 'app' / 'runtime' / 'VERSION').read_text().strip())
SOURCE = ROOT / 'dist' / ('neroli-%s-source.tar.gz' %
                          (ROOT / 'app' / 'runtime' / 'VERSION').read_text().strip())
MEDIA = ROOT / 'store' / 'apps' / 'neroli'


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--local', action='store_true',
                      help='file:// URL under /data/store/data, for a device test')
    mode.add_argument('--github', metavar='OWNER/REPO',
                      help='GitHub Releases repository, e.g. jack/neroli')
    mode.add_argument('--base-url', metavar='URL',
                      help='direct HTTPS directory holding the package')
    args = parser.parse_args()

    if not PACKAGE.is_file():
        raise SystemExit('missing package: %s (run scripts/make-package.sh)' % PACKAGE)
    version = (ROOT / 'app' / 'runtime' / 'VERSION').read_text().strip()
    entry = json.loads(ENTRY.read_text())
    if args.local:
        out = ROOT / 'dist' / 'store-local'
        entry['release'] = {
            'url': 'file:///data/store/data/' + PACKAGE.name,
            'version': version,
            'sha256': sha256(PACKAGE),
            'size': PACKAGE.stat().st_size,
        }
    elif args.github:
        out = ROOT / 'dist' / 'store-github'
        entry['release'] = {
            'github': args.github,
            'tag_prefix': 'v',
            'asset': 'neroli-{version}-bananaos-aarch64.tar.gz',
        }
    else:
        out = ROOT / 'dist' / 'store-url'
        entry['release'] = {
            'url': args.base_url.rstrip('/') + '/' + PACKAGE.name,
            'version': version,
            'sha256': sha256(PACKAGE),
            'size': PACKAGE.stat().st_size,
        }

    if out.exists():
        shutil.rmtree(out)
    (out / 'apps' / 'neroli').mkdir(parents=True)
    shutil.copytree(MEDIA, out / 'apps' / 'neroli', dirs_exist_ok=True)
    shutil.copy2(PACKAGE, out / PACKAGE.name)
    shutil.copy2(PACKAGE.with_name(PACKAGE.name + '.sha256'), out / PACKAGE.with_name(PACKAGE.name + '.sha256').name)
    if SOURCE.is_file():
        shutil.copy2(SOURCE, out / SOURCE.name)
        if SOURCE.with_name(SOURCE.name + '.sha256').is_file():
            shutil.copy2(SOURCE.with_name(SOURCE.name + '.sha256'),
                         out / (SOURCE.name + '.sha256'))
    (out / 'catalog-entry.json').write_text(json.dumps(entry, ensure_ascii=False, indent=2) + '\n')
    print(json.dumps(entry, ensure_ascii=False, indent=2))
    print('bundle: %s' % out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
