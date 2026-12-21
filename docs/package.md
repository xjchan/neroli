# Packaging

## Build

```sh
sh scripts/build-native.sh        # build/vk_kms (and the probe programs)
sh scripts/build-mali-kbase.sh    # artifacts/mali-kbase/... no-runtime-pm.ko
sh scripts/make-package.sh        # dist/neroli-<version>-bananaos-aarch64.tar.gz
```

The package has **no top folder** (the Store's `root: "."`), and the app
installs itself:

```text
VERSION
runtime/0.1.0/VERSION
runtime/0.1.0/run.py
runtime/0.1.0/compat.py
runtime/0.1.0/neroli_update.py
runtime/0.1.0/neroli
runtime/0.1.0/neroli_vk.so
runtime/0.1.0/mali_kbase.ko
runtime/0.1.0/lib/{mali.json,libmali.so.1,libMaliVulkan.so.1,libvulkan.so.1,…}
runtime/0.1.0/assets/{icon,screen}.png
```

The compressed package is about 42 MiB, including the ~60 MB ARM userspace
driver.  The exact size is printed by `scripts/make-package.sh`.

## Install

The Store's layout entry runs the app's own installer on the unpacked package:

```json
"package": {
  "root": ".",
  "dest": "/storage/banana/neroli",
  "check": "current",
  "keep": ["userdata"],
  "version_file": "current",
  "version_match": "([0-9][0-9.]*)",
  "setup": ["python3", "{package}/runtime/{version}/neroli_update.py",
            "--setup", "{package}", "--dest", "{dest}"]
}
```

`--tiles` and `--systems-conf` default beside `--dest` when it ends in
`banana/neroli` (`<root>/store/tiles` and `<root>/banana/systems.conf`), so a
Store test in a fake root stays in that root; the handheld resolves them to
`/data/store/tiles` and `/data/banana/systems.conf`.  Explicit paths override.

`neroli_update.py --setup`:

1. finds the version's runtime and checks that its files, the self-built kernel
   module and the bundled userspace Mali driver are present;
2. checks the module's vermagic against the running kernel;
3. copies `runtime/<version>` into `<dest>/runtime/<version>`, updates `current`
   (keeping the old version in `previous`) and creates
   `userdata/{save,system,config,home,data,logs}`;
4. writes the shared tile `/data/store/tiles/` (`Neroli.sh`, its line in
   `gamelist.xml`, `images/neroli-icon.png` and `images/neroli-tile.png`); both
   are one square 512 cream picture of the mark (the same shape GBA DS's shelf
   art uses), and the same art goes to `media/box/Neroli.png` for themes that
   read that;
5. writes `/data/banana/neroli/neroli-3ds` and sets
   `[3ds] run = /data/banana/neroli/neroli-3ds %ROM%` and
   `ext = 3ds cci cxi 3dsx zcci sh` in `/data/banana/systems.conf` (the card's
   systems list, merged over the image's), so the 3DS shelf lists cartridge
   dumps and starts this app (`.sh` Pocket Native launchers are handed back to
   the image's `run-3ds`); `.cia` installers are kept off the shelf.

The in-app settings screen writes `userdata/config/neroli.conf` (see
`docs/settings.md`); the installer only creates the directory.

`--no-3ds` skips 5–6.  `--enable-3ds` points the shelf at an installed runtime
later without reinstalling.  The installer saves the previous `[3ds]` run/ext in
`shelf-backup.json`; the Store runs the generated `neroli-pre-remove` before
uninstalling, restoring that reference and removing Neroli's listing pictures.

A hand install is the same command:

```sh
sh scripts/install-dev.sh        # builds, copies to /tmp, runs the installer
```

The menu reads the systems list at startup: restart it (or reboot) after a
switch for the shelf to use the new `run` line.

## Catalog entry

`store/catalog-entry.json` is one app object for the Store catalog (`schema: 1`),
with the media in `store/apps/neroli/`.  Its `release` block points at the
GitHub release in `xjchan/neroli`; regenerate the publishable entry with:

```sh
python3 scripts/make-store-entry.py --local          # file:// package for a device test
python3 scripts/make-store-entry.py --github xjchan/neroli  # GitHub Releases
python3 scripts/make-store-entry.py --base-url URL   # a pinned package URL
```

Each mode writes `dist/store-{local,github,url}/catalog-entry.json`, the media,
the package and the source.  `scripts/install-store-local.sh` merges the local
entry into the handheld's catalog; the Store's own CLI can then refresh and
install it.  Fields follow the Store's documented layout (`store/README.md` in
the BananaLinux tree).  The China Edition submission uses the `china-edition`
branch of `zjz1012/BananaLinux`; see `store/README.md` for the PR layout.

## Driver and licensing

The `mali_kbase` kernel module is built from the Rocknix source (GPL-2.0) and
is required in the package runtime; its build, validation and runtime-PM
caveat are documented in [docs/mali-kbase.md](mali-kbase.md).  The ARM
userspace `libmali` is proprietary under the Mali EULA and is bundled in the
package runtime (`runtime/<version>/lib/`); `scripts/make-package.sh` requires
it at build time (`MALI_LIB=...` overrides the input directory).  The Mali
EULA and the other notices are copied into the package; the GPL source for the
`libmali-hook.so.1` is in the source archive under `third_party/mali-hook/`.

The Azahar core is GPL-3.0-or-later; the `neroli` frontend, `run.py`, `compat.py` and the
installer are part of this project's source.
