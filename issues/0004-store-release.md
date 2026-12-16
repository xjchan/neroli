# Publishing: release, updater and the Mali EULA

## Release

`store/catalog-entry.json` is a local catalog entry with no `release` block.
To put the app in the Store:

- tag a release and attach
  `neroli-<version>-bananaos-aarch64.tar.gz` plus its `.sha256`;
- add `"release": {"github": "<owner>/<repo>", "tag_prefix": "v",
  "asset": "neroli-{version}-bananaos-aarch64.tar.gz"}` to the entry;
- the Store's install path already uses the app's own installer
  (`runtime/<version>/neroli_update.py --setup`), so updates keep `userdata`.

## Updater

There is no in-app update UI yet.  `neroli_update.py` can be called by hand
and by the Store; the version is in `<dest>/current` and the previous version
is kept in `<dest>/previous`.

## Mali EULA

The `mali_kbase` kernel module is now self-built from the Rocknix GPL source and
is carried in the package runtime; its source is in the source archive (see
`docs/mali-kbase.md`).  ARM's userspace `libmali` is still under the Mali EULA
and is not carried by default: the installer looks for an installed EasyCast and
borrows it.  Before a release that carries the userspace driver:

1. Confirm that the Mali EULA allows redistributing the userspace ICD with a
   third-party app package.
2. Keep the userspace blob paired with a kernel module built for the running
   BananaOS kernel; `compat.py` refuses a module with the wrong vermagic.

Until then the app depends on EasyCast being installed for userspace libmali,
and the installer says so when it cannot find it.
