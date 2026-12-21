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

The `mali_kbase` kernel module is self-built from the Rocknix GPL source and is
carried in the package runtime; its source is in the source archive (see
`docs/mali-kbase.md`).  ARM's userspace `libmali` is still proprietary under the
Mali EULA, but it is now bundled in the package runtime under that licence, so
the app no longer depends on an installed EasyCast.  The package includes
`LICENSES/proprietary/Mali-EULA.txt` and the related notices; the GPL source for
the bundled `libmali-hook.so.1` is in the source archive under
`third_party/mali-hook/`.

Before a public release:

1. Keep the Mali EULA and notices with every copy of the package; do not
   redistribute the userspace driver without them.
2. Keep the userspace blob paired with a kernel module built for the running
   BananaOS kernel; `compat.py` refuses a module with the wrong vermagic.
3. Include the source archive, which carries the hook source and the kernel
   module source.
