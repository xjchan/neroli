# Publishing: release, updater and the Mali EULA

## Release

`store/catalog-entry.json` is a local catalog entry with no `release` block.
To put the app in the Store:

- tag a release and attach
  `azahar-<version>-bananaos-aarch64.tar.gz` plus its `.sha256`;
- add `"release": {"github": "<owner>/<repo>", "tag_prefix": "v",
  "asset": "azahar-{version}-bananaos-aarch64.tar.gz"}` to the entry;
- the Store's install path already uses the app's own installer
  (`runtime/<version>/azahar_update.py --setup`), so updates keep `userdata`.

## Updater

There is no in-app update UI yet.  `azahar_update.py` can be called by hand
and by the Store; the version is in `<dest>/current` and the previous version
is kept in `<dest>/previous`.

## Mali EULA

The Mali `mali_kbase.ko` and `libmali` are ARM's.  The package does not carry
them by default: the installer looks for an installed EasyCast and borrows it.
Two questions before a release that carries its own driver:

1. Does the Mali EULA allow redistributing the module and the ICD with a
   third-party app package?
2. A module built for each BananaOS kernel would have to be produced and
   signed off; the app's vermagic check already refuses the wrong one.

Until then the app depends on EasyCast being installed, and the installer says
so when it cannot find a driver.
