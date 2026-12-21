# Store entry

`catalog-entry.json` is one app for BananaOS's Store catalog (`store/catalog.json`,
`schema: 1`).  The Store maps `/storage` to `/data` on BananaOS:

- `package.dest` `/storage/banana/neroli` → `/data/banana/neroli`;
- `menu.folder` `/storage/.config/rocknixds/apps/neroli` →
  `/data/store/tiles` (the menu's shared Apps shelf).

The package is a `.tar.gz` with no top folder and an installer of its own
(`package.setup`), so the Store runs it instead of moving files.  The package's
`pre_remove` script restores the previous 3DS shelf reference and removes the
listing pictures when the Store uninstalls it:

```sh
python3 {package}/runtime/{version}/neroli_update.py --setup {package} --dest {dest}
```

`apps/neroli/icon.png` is the catalog icon; `screen.png` is the title image and
`screen-saves.png`, `screen-settings.png` and `screen-motion.png` are the
listing screenshots.  The menu's Apps shelf does not read those: it draws a
tile's box art from `/data/store/tiles/media/box/<name>.png`, which the
installer writes from the package's `assets/box.png`.  `scripts/make-package.sh`
builds the package; `docs/package.md` describes it.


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

Tag a GitHub release `v<version>` in `xjchan/neroli` with
`neroli-<version>-bananaos-aarch64.tar.gz`, its `.sha256` and the source
archive, then generate the entry:

```sh
python3 scripts/make-store-entry.py --github xjchan/neroli
```

The generated `dist/store-github/catalog-entry.json` already contains the
release block; the media are in `store/apps/neroli/`.  The China Edition Store
catalogue is `store/catalog.json` on the `china-edition` branch of
[`zjz1012/BananaLinux`](https://github.com/zjz1012/BananaLinux); follow
[PR #5](https://github.com/zjz1012/BananaLinux/pull/5): add the media under
`store/apps/neroli/`, append the entry to `store/catalog.json`, then open the
PR against `china-edition`.  Run its catalog check before submitting:

```sh
python3 -I store/check-catalog.py store/catalog.json
```
