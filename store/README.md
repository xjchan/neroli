# Store entry

`catalog-entry.json` is one app for BananaOS's Store catalog (`store/catalog.json`,
`schema: 1`).  The Store maps `/storage` to `/data` on BananaOS:

- `package.dest` `/storage/banana/neroli` → `/data/banana/neroli`;
- `menu.folder` `/storage/.config/rocknixds/apps/neroli` →
  `/data/store/tiles` (the menu's shared Apps shelf).

The package is a `.tar.gz` with no top folder and an installer of its own
(`package.setup`), so the Store runs it instead of moving files:

```sh
python3 {package}/runtime/{version}/neroli_update.py --setup {package} --dest {dest}
```

`apps/neroli/icon.png` and `apps/neroli/screen.png` are the media the catalog
entry names.  The menu's Apps shelf does not read those: it draws a tile's box
art from `/data/store/tiles/media/box/<name>.png`, which the installer writes
from the package's `assets/box.png`.  `scripts/make-package.sh` builds the package;
`docs/package.md` describes it.


## Local test

```sh
sh scripts/make-package.sh
python3 scripts/make-store-entry.py --local
BUNDLE=dist/store-local sh scripts/install-store-local.sh
```

That merges the entry into `/data/store/data/catalog.json` (backup:
`catalog.json.neroli-backup`), copies the media and package under
`/data/store/data`, and the Store's CLI can install it:

```sh
RNDS_STORE_CATALOG=file:///data/store/data/catalog.json \
  /usr/share/banana/apps/store/rocknixds-store refresh
RNDS_STORE_CATALOG=file:///data/store/data/catalog.json \
  /usr/share/banana/apps/store/rocknixds-store install neroli
```

## Publishing

For the official Store, tag a GitHub release `v<version>` with
`neroli-<version>-bananaos-aarch64.tar.gz` and its `.sha256` (and the source
archive), then generate the entry:

```sh
python3 scripts/make-store-entry.py --github OWNER/REPO
```

Submit the entry and `apps/neroli/` media to the BananaOS Store catalog.
