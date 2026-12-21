# Rockchip Mali hook sources

These are the corresponding sources for the `libmali-hook.so.1` that Neroli
ships in `runtime/<version>/lib/`:

- `hook.c` and `injector.c` — Rockchip Electronics Co., Ltd, GPL-2.0-or-later
  (see the notice at the top of `hook.c`);
- `meson.build` — the hook build description from the ROCKNIX `libmali`
  packaging.

The files are copied from the `libmali-hook/` directory of the corresponding
source archive for the validated driver set:
`easycast-0.3.1-gpl-sources.tar.gz` (SHA-256
`12f6e17aa7d8293b01260f7682c2b3081592995987715e7874c0322e656895f3`), which
carries the ROCKNIX libmali hook source for the same binary ROCKNIX shipped.
The hook itself comes from the ROCKNIX `libmali` tree
(<https://github.com/ROCKNIX/libmali>) and is not part of ARM's proprietary
driver.

The ARM `libmali.so.1` and the tiny Vulkan/EGL/GBM wrapper libraries are
proprietary and are redistributed under `LICENSES/proprietary/Mali-EULA.txt`.
Their notices are in `LICENSES/proprietary/EasyCast-THIRD-PARTY.txt` and
`THIRD_PARTY_NOTICES.md`.
