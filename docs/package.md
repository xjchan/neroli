# Packaging

## Build

```sh
sh scripts/build-native.sh        # build/vk_kms (and the probe programs)
sh scripts/make-package.sh        # dist/azahar-<version>-bananaos-aarch64.tar.gz
sh scripts/make-package.sh --with-driver   # also carry EasyCast's Mali blobs (test only)
```

The package has **no top folder** (the Store's `root: "."`), and the app
installs itself:

```text
VERSION
runtime/0.1.0/VERSION
runtime/0.1.0/run.py
runtime/0.1.0/compat.py
runtime/0.1.0/azahar_update.py
runtime/0.1.0/vk_kms
runtime/0.1.0/azahar_vk.so
runtime/0.1.0/assets/{icon,screen}.png
[ mali_kbase.ko, lib/…  with --with-driver ]
```

The compressed package is about 18 MB (64 MB core; 18 MB gzip).

## Install

The Store's layout entry runs the app's own installer on the unpacked package:

```json
"package": {
  "root": ".",
  "dest": "/storage/banana/azahar",
  "check": "current",
  "keep": ["userdata"],
  "version_file": "current",
  "version_match": "([0-9][0-9.]*)",
  "setup": ["python3", "{package}/runtime/{version}/azahar_update.py",
            "--setup", "{package}", "--dest", "{dest}"]
}
```

`azahar_update.py --setup`:

1. finds the version's runtime and checks its files;
2. finds a Mali module (the package itself, then an installed EasyCast, then the
   development copy) and checks its vermagic against the running kernel;
3. copies `runtime/<version>` into `<dest>/runtime/<version>`, moves `current`
   (keeping `previous`) and creates `userdata/{save,system,config,home,data,logs}`;
4. writes the tile `/data/store/tiles/azahar/` (`Azahar.sh`, `gamelist.xml`,
   `images/{icon,screen}.png`);
5. writes `/data/banana/azahar/azahar-3ds` and sets
   `[3ds] run = /data/banana/azahar/azahar-3ds %ROM%` and
   `ext = 3ds cci cxi 3dsx zcci sh` in `/data/banana/systems.conf` (the card's
   systems list, merged over the image's), so the 3DS shelf lists native dumps
   and starts this app (`.sh` Pocket Native launchers are handed back to the
   image's `run-3ds`);
6. copies Peel's `save`/`system` files the app does not have yet into
   `userdata/`, once, before the switch (marker `.peel-migrated`).

The in-app settings screen writes `userdata/config/azahar.conf` (see
`docs/settings.md`); the installer only creates the directory.

`--no-3ds` skips 5–6.  `--enable-3ds` / `--revert-3ds` switch the shelf later
without reinstalling (`--revert-3ds` restores the image's
`/usr/libexec/banana/run-3ds %ROM%`, and with it Peel).

A hand install is the same command:

```sh
sh scripts/install-dev.sh        # builds, copies to /tmp, runs the installer
```

To go back to Peel:

```sh
python3 /data/banana/azahar/runtime/0.1.0/azahar_update.py --revert-3ds
```

The menu reads the systems list at startup: restart it (or reboot) after a
switch for the shelf to use the new `run` line.

## Catalog entry

`store/catalog-entry.json` is one app object for the Store catalog (`schema: 1`),
with the media in `store/apps/azahar/`.  It has no `release` block yet: the
catalog entry is local until there is a release to point at.  Fields follow the
Store's documented layout (`store/README.md` in the BananaLinux tree).

## Driver and licensing

The Mali kernel module and `libmali` are ARM's, under the Mali EULA.  This
repository does not commit them; they are extracted from EasyCast for testing
into `output/vendor-gpu/easycast`.  A released package can either:

- borrow the driver from an installed EasyCast (today's default; the installer
  says so when no driver is found), or
- carry its own copy (`--with-driver`), which needs the EULA question settled
  and the module rebuilt for each BananaOS kernel.

The Azahar core is GPL-2.0-or-later; `vk_kms`, `run.py`, `compat.py` and the
installer are part of this project's source.
