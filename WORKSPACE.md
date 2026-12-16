# Workspace

This is the standalone workspace for Neroli, the 3DS frontend for BananaOS (built on the Azahar core).  It was copied from
`/home/jack/Workspace/PeeledOS` on 2026-12-09.  The app and core builds now use
only the copies under `output/vulkan-feasibility` (toolchain, staging, hostroot,
core source); no PeeledOS path is needed.

Included:

- the project documentation, launcher, installer, tile and catalog entry;
- `output/vulkan-feasibility/peel-build/core-src` (Azahar core source) and the
  probe programs (`vkexport_test.c`, `vkimport_test.c`, `uinput_pad.c`,
  `drmmaster_test.c`);
- `output/vulkan-feasibility/{deploy,toolchain,staging,hostroot,native-tools,libretro}`;
- the `vk_kms.c` / `vktest_vk.c` sources and the CMake toolchain files;
- `app/` (runtime, installer, compat, tile), `store/` (catalog entry and media),
  `scripts/` (build, package, device helpers), `dist/` (built packages) and
  `artifacts/` (validation logs and frame dumps).

Not included:

- the 7 GB duplicate `test (copy).img` and the test boot images;
- the Rockchip 6.1 kernel source/build;
- Mesa/Linux source and build trees;
- the old `peel-build/core` Ninja build directory (the core binary used by the
  app is `output/vulkan-feasibility/deploy/lib/neroli_vk.so`).

Local-only inputs (ignored, not committed):

- `research/panvk-bifrost` — the earlier driver investigation, logs and issues;
- `openspec/` — local planning notes;
- `output/vendor-gpu/easycast` — extracted EasyCast 0.3.1 driver package used
  for the Mali kbase/libmali validation;

The build cache was intentionally left out: its CMake/Ninja files contain
absolute paths from the old workspace.  The core can be configured again from
`peel-build/core-src` with the copied toolchain.
