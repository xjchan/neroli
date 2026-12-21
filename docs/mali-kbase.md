# Mali kernel module (mali_kbase) self-build

Neroli's frontend needs the Mali kernel driver (`mali_kbase.ko`) and ARM's
userspace Vulkan driver (`libMaliVulkan.so.1`).  The package carries both: this
tree builds the kernel module, and the userspace driver set validated for it
(the ROCKNIX libmali binaries also shipped in EasyCast 0.3.1) is bundled under
`runtime/<version>/lib/`.  EasyCast's third-party notice names the matching
kernel source:

- Rocknix `mali_kbase` at commit
  [`39da994bb6fc8819e5e8c1873907dd21d17e53c1`](https://github.com/rocknix/mali_kbase/tree/39da994bb6fc8819e5e8c1873907dd21d17e53c1),
  whose module reports `r54p2-02eac0 (UK version 11.46)`;
- three RK3566 Mali Bifrost patches from the Rocknix distribution.

The kernel module is GPL-2.0.  This tree builds it from that source.  The
userspace `libmali` remains ARM's proprietary binary under the Mali EULA and is
not built here.

## Inputs

The large inputs are in `.work/mali-kbase/` and are deliberately not
committed:

| input | version / provenance |
|---|---|
| `src/linux-7.2.7` | Linux 7.2.7 source |
| `build/linux-7.2.7` | out-of-tree build tree, prepared for `7.2.7-banana` |
| `src/mali_kbase` | Rocknix `mali_kbase` at `39da994` |
| `patches/mali-kbase/mali-bifrost/` (tracked) | Rocknix RK3566 patches 001 (WQ_PERCPU), 002 (lowercase IRQs first), 003 (regulator balance) |
| `patches/mali-kbase/000-disable-runtime-pm.patch` (tracked) | `#undef KBASE_PM_RUNTIME`; the runtime-PM-off variant is the one validated on this device |
| `patches/mali-kbase/config/` (tracked) | `linux-rocknix.config` + `linux-banana.fragment`; merged `CONFIG_LOCALVERSION="-banana"` |
| `output/vulkan-feasibility/toolchain` | `aarch64-buildroot-linux-gnu` GCC 14.3.0 |
| `output/vulkan-feasibility/hostroot` | host tools (modpost helpers) |

The prepared kernel tree must advertise `include/config/kernel.release` as
`7.2.7-banana`; the module needs the matching headers and vermagic.  The
kernel source/build tree came from the BananaOS/Rocknix BSP and is not
recreated by the build script.  The two config files are tracked under
`patches/mali-kbase/config/`; a different checkout needs the same Linux 7.2.7
source configured with them and prepared out-of-tree.  The script checks the
release and the build-tree paths before compiling.  The kernel source itself is
not committed; it is the user's operating-system kernel source, provided by the
BananaOS/Rocknix BSP.

The module build does not need a complete kernel build.  The prepared tree
does not have a full `Module.symvers`, so modpost reports missing-symbol
warnings.  The resulting module's undefined kernel symbols are resolved by the
running 7.2.7-banana kernel at load time.  The optional `REFERENCE` check
compares that symbol set with a working reference module.

## Build

```sh
# validated build: runtime PM disabled (the default)
sh scripts/build-mali-kbase.sh

# optional upstream runtime-PM build; it fails probe on this device
# (REFERENCE is an optional working module; pass its path)
REFERENCE="/path/to/reference/mali_kbase.ko" \
  RUNTIME_PM=1 sh scripts/build-mali-kbase.sh
```

The script:

1. checks the kernel release (`7.2.7-banana`), the Rocknix commit/version, and
   the prepared kernel-tree paths;
2. applies any of the three Bifrost patches that are not already present;
3. applies `000-disable-runtime-pm.patch` by default (`RUNTIME_PM=0`) and
   restores the source to runtime PM on exit; `RUNTIME_PM=1` leaves runtime PM
   in the build;
4. cleans the KMD object files and builds
   `CONFIG_MALI_MIDGARD=m CONFIG_MALI_PLATFORM_NAME=devicetree
   CONFIG_MALI_REAL_HW=y` with `KDIR` pointing at the prepared build tree;
5. verifies `version` and `vermagic`, optionally compares undefined symbols
   with the reference module (runtime-PM-on build only), and writes the artifact
   and its `.sha256`.

Outputs:

```
artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.ko
artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.ko.sha256
artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.no-runtime-pm.ko
artifacts/mali-kbase/mali_kbase.r54p2-02eac0.7.2.7-banana.no-runtime-pm.ko.sha256
```

## Built modules

| variant | sha256 | version | srcversion | undefined kernel symbols | device result |
|---|---|---|---|---|---|
| runtime PM on | `b85a2eb1c98e0384254afb176d6845d240d19e0bf3f20cfbb42faa9c6c65759e` | `r54p2-02eac0` | `5B595DA6721761270CC889E` | 301, same set as EasyCast | probe fails on this device (genpd usage count) |
| runtime PM off | `603b3cb654fa921c65660d469bba5c24c056aceb9cfcea6b7da6ddafb01167c7` | `r54p2-02eac0` | `4A1884704BD7784B471E41F` | 293 (8 PM-runtime symbols removed) | **validated** |

Both have vermagic `7.2.7-banana SMP preempt mod_unload aarch64`.  The
runtime-PM-on build passed the userspace `compat.check` but its probe fails; the
runtime-PM-off build passed the same check and probes successfully.

## Validation

Tested on the Anbernic RG DS, BananaOS 0.7.0, kernel `7.2.7-banana`, with
Mali-G52 29.1.0 userspace libmali, on 2026-12-17 (device UTC 2026-12-16).
Each test used Mario Kart 7, `VKTEST_FRAMES=10`, through
`scripts/test-launcher.sh`.  The 10-frame mode is a driver smoke test, not a
performance measurement.  Local validation evidence (ignored by Git) is under
`artifacts/mali-kbase/validation/`.

- **Runtime-PM-on module: probe rejected.**  With the module in
  `/tmp/neroli-candidate-driver`, the app passed `compat.check` but the run
  ended with `ERROR CV-200: could not load the Mali driver; mali0 did not
  appear after insmod`, then `CV-210 Panfrost restored` and `status=2`
  ([run log](artifacts/mali-kbase/validation/run-runtime-on-probe-fail.log)).
  dmesg has `kbase_device_runtime_init: Device runtime usage count unexpectedly
  non zero 1`, `Early device initialization failed error = -22` and `probe with
  driver mali failed with error -22`.
- **Runtime-PM-off module: validated.**  The same test with
  `603b3cb6...no-runtime-pm.ko` logged `CV-202 mali_kbase loaded from
  /tmp/neroli-candidate-driver`, `CV-301 frontend exit status=0`, `CV-210
  Panfrost restored` and `CV-900 done, status=0`
  ([run log](artifacts/mali-kbase/validation/run-runtime-off-candidate.log)).
  dmesg ends with `Probed as mali0`
  ([dmesg](artifacts/mali-kbase/validation/dmesg-mali-validation.txt)).
  The frontend reports `VK_DRIVER: Mali-G52 29.1.0`, renders `frames=10` and
  exits 0 with `KMS: busy=0 timeout=0`
  ([frontend log](artifacts/mali-kbase/validation/frontend-runtime-off-candidate.log)).
- **Installed integration: validated.**  A package built with
  `CORE=artifacts/azahar_libretro.clear-written-default.so` (the non-LTO
  `57c8b370` core) and `MALI_KBASE=...no-runtime-pm.ko` was installed with its
  own new installer; the previous runtime was backed up to
  `/data/banana/neroli/userdata/backup/runtime-0.1.0-before-selfbuilt.tar.gz`.
  The installed app then logged `CV-102 module
  /data/banana/neroli/runtime/0.1.0/mali_kbase.ko`, loaded that module
  (`CV-202 ...`), rendered 10 frames with `VK_DRIVER: Mali-G52 29.1.0` and
  exited 0 with Panfrost restored
  ([run log](artifacts/mali-kbase/validation/run-integration-installed.log),
  [frontend log](artifacts/mali-kbase/validation/frontend-integration-installed.log),
  [installed hashes](artifacts/mali-kbase/validation/installed-hashes.txt)).

The runtime at the time of this validation had `mali_kbase.ko` `603b3cb6...`,
`run.py` `534d7e1e...`, `neroli_vk.so` `57c8b370...` and frontend `cd00e694...`.
The package now also bundles the same validated userspace libmali set in
`runtime/<version>/lib/`, so the installed app no longer borrows it from
EasyCast.  Runtime PM is disabled in the validated module because the upstream
runtime-PM build fails probe on this device; the GPU is powered while this
module is loaded.  The menu continues to use Panfrost.

## App integration

The runtime and package now keep the kernel module separate from the userspace
driver:

- `scripts/make-package.sh` requires the runtime-PM-off artifact from
  `artifacts/mali-kbase/` (override with `MALI_KBASE=...`), puts it into
  `runtime/<version>/mali_kbase.ko`, and copies the userspace driver from
  `output/vendor-gpu/mali/lib` (override with `MALI_LIB=...`) into
  `runtime/<version>/lib/`.
- `app/runtime/run.py` has `find_driver()` and `find_module()`: both search
  `NEROLI_DRIVER` first, then the app runtime and app root.  There is no
  EasyCast search path.
- `app/runtime/neroli_update.py` requires the runtime's module and all bundled
  userspace libraries, validates the module and records the driver path in the
  install result.
- The source package includes the Rocknix `mali_kbase` source at `mali-kbase/`,
  the patches/configs under `patches/mali-kbase/`, and the GPL source of the
  bundled `libmali-hook.so.1` under `third_party/mali-hook/`.

## Licensing

- `mali_kbase`: GPL-2.0; built from the Rocknix source above.
- `libmali` / `libMaliVulkan.so.1` and the small EGL/GBM/GLES wrappers: ARM
  proprietary, Mali EULA; bundled in the package under that licence.  Keep
  `LICENSES/proprietary/Mali-EULA.txt` and the notices with every copy.
- `libmali-hook.so.1`: Rockchip GPL-2.0-or-later; source in
  `third_party/mali-hook/`.  The validated binary set came from ROCKNIX libmali
  as shipped in EasyCast 0.3.1; its package notice is
  `LICENSES/proprietary/EasyCast-THIRD-PARTY.txt`.
