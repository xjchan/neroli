# Store entry

`catalog-entry.json` is one app for BananaOS's Store catalog (`store/catalog.json`,
`schema: 1`).  The Store maps `/storage` to `/data` on BananaOS:

- `package.dest` `/storage/banana/azahar` → `/data/banana/azahar`;
- `menu.folder` `/storage/.config/rocknixds/apps/azahar` →
  `/data/store/tiles/azahar` (the menu's Apps shelf).

The package is a `.tar.gz` with no top folder and an installer of its own
(`package.setup`), so the Store runs it instead of moving files:

```sh
python3 {package}/runtime/{version}/azahar_update.py --setup {package} --dest {dest}
```

`apps/azahar/icon.png` and `apps/azahar/screen.png` are the media the catalog
entry names.  `scripts/make-package.sh` builds the package;
`docs/package.md` describes it.
