# App runtime (Neroli)

What the app installs as `/data/banana/neroli/runtime/<version>/`:

- `run.py` — launcher: uses the bundled Mali driver, checks the kernel, loads
  it, starts `neroli`, always restores Panfrost; logs under `userdata/logs/`.
- `compat.py` — the module/kernel check (vermagic vs `uname -r`, aarch64).
- `neroli_update.py` — installer, also the Store's `setup` hook.
- `VERSION` — the app version.
- `mali_kbase.ko` — self-built Mali kernel module.
- `lib/` — bundled ARM Mali userspace driver (libmali, Vulkan ICD/loader, hook).
- `assets/` — pictures the installer puts on the tile.
- `run.py` also handles a `.cia` argument by installing it into the emulated
  NAND.  `.cia` files are not listed by the 3DS shelf or the picker; the picker's
  `INSTALL CIA...` row installs everything in `/data/roms/3ds/cia`.

Binaries are not committed: `neroli_vk.so` is built from the Azahar fork in the
`third_party/azahar` submodule, and the `neroli` frontend is built from
`output/vulkan-feasibility/vk_kms.c` in this repository.
The package runtime carries `mali_kbase.ko` (self-built from the Rocknix
source) and the ARM Mali userspace driver in `lib/`; the latter is
proprietary and redistributed under ARM's EULA.

`neroli_update.py` also writes `/data/banana/neroli/neroli-3ds` (the launcher
the 3DS shelf's `run` line points at) and the `[3ds] run` override in
`/data/banana/systems.conf`; `--enable-3ds` points the shelf at the app again.

The tile entry (`app/tiles/Neroli.sh`) and the Store entry
(`store/catalog-entry.json`) are the two ways the app is started/installed.
