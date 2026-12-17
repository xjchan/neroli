# Workspace

This is the standalone workspace for Neroli, the 3DS frontend for BananaOS (built on the Azahar core).  It was copied from
`/home/jack/Workspace/PeeledOS` on 2026-12-09.  The toolchain, staging and hostroot
remain under `output/vulkan-feasibility`; the Azahar core source is the pinned
submodule `third_party/azahar` (the `azahar-neroli` fork, branch `neroli/rt10`).
No PeeledOS path is needed.

Included:

- the project documentation, launcher, installer, tile and catalog entry;
- `third_party/azahar` — the Azahar core fork (a submodule, branch
  `neroli/rt10`) and its submodules;
- the probe programs under `output/vulkan-feasibility` (`vkexport_test.c`,
  `vkimport_test.c`, `uinput_pad.c`, `drmmaster_test.c`);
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
- `output/vendor-gpu/mali/lib` — the ARM Mali userspace driver set (Mali EULA)
  that `scripts/make-package.sh` bundles in `runtime/<version>/lib/`.  The
  validated set is the ROCKNIX libmali 20261101/RK3566 g29p1 binaries shipped
  in EasyCast 0.3.1; `MALI_LIB` can point at another directory;
- `output/vendor-gpu/easycast` — the older extracted EasyCast package, kept for
  reference and validation history; the build and installed app no longer use
  it;

The build cache was intentionally left out: its CMake/Ninja files contain
absolute paths from the old workspace.  The old snapshot
`output/vulkan-feasibility/peel-build/core-src` is ignored and kept only as a
backup; the core is configured from `third_party/azahar` with the copied
toolchain.  Initialize the submodule (and its submodules) first:

    git submodule update --init --recursive

`patches/` documents individual changes, not the complete difference between
the core fork and upstream Azahar; the fork's commits are the full record.
