# App runtime (Neroli)

What the app installs as `/data/banana/neroli/runtime/<version>/`:

- `run.py` — launcher: finds the Mali driver, checks the kernel, loads it,
  starts `neroli`, always restores Panfrost; logs under `userdata/logs/`.
- `compat.py` — the module/kernel check (vermagic vs `uname -r`, aarch64).
- `neroli_update.py` — installer, also the Store's `setup` hook.
- `VERSION` — the app version.
- `assets/` — pictures the installer puts on the tile.
- `run.py` also handles a `.cia` argument by installing it into the emulated
  NAND; the picker offers the same for a picked `.cia`.

Binaries are not committed: `neroli_vk.so` is built from the Azahar core source
and the `neroli` frontend from this repository (`output/vulkan-feasibility/vk_kms.c`); the
Mali blobs come from EasyCast and are subject to ARM's EULA.

`neroli_update.py` also writes `/data/banana/neroli/neroli-3ds` (the launcher
the 3DS shelf's `run` line points at) and the `[3ds] run` override in
`/data/banana/systems.conf`; `--revert-3ds` puts the image's launcher back.

The tile entry (`app/tiles/Neroli.sh`) and the Store entry
(`store/catalog-entry.json`) are the two ways the app is started/installed.
