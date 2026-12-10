# Performance: Neroli app vs Peel

Same handheld (RG DS, BananaOS 0.6.0.1, kernel 7.2.7-banana), same game
(Super Mario 3D Land, 400x480), same clock profile (`banana-perf performance`,
which the menu applies to the 3DS system), 30 s runs, measured from the
frontends' own counters.

## Numbers

| | Peel (GL core, Panfrost) | Neroli app (Vulkan core, Mali) |
|---|---|---|
| Title screen | 59.4 FPS (1749 frames / 30.4 s) | 59.0 FPS (1800 frames / 30.5 s) |
| World 1-1 (after A, A) | 59.4 FPS (same pad) | 58.9 FPS (1800 frames / 30.5 s) |
| Core's own report | 60.0 FPS emulation | "last 300 VBlanks in 5.0 s" (60.0) |
| Per-frame CPU | p50 2.85 ms, p99 21.0 ms | core ~9 ms + presenter ~0.3 ms |
| Frames over 33 ms | 3 / 1749 | 7–8 / 1800 |
| RSS | 343 MB | 536 MB (64 MiB upload buffer) |
| First screen | 0.95 s | ~1.9 s (driver load + buffer allocation at 1.25 s) |
| Stability | GL core, Panfrost | no PanVK page fault (that was the PanVK path) |

Peel's numbers are from `/data/peel/last.log` (`retro_run p50`, `maxrss`,
`첫 화면`); the app's from `VK_KMS_STATS=1` in the frontend log and the core's
`ReportGpuTime` lines.  The in-game frame dump is `artifacts/play-panel1.png`.

## Verdict

- In this scene both are locked to the 60 Hz panel and both emulate in real
  time.  **The app is not faster than Peel.**
- Peel still has less per-frame CPU (p50 2.85 ms against the app's ~9 ms of
  core work), and it shows its first frame twice as fast.  The upload-buffer
  rebuild (512 → 64 MiB) closed much of the memory gap: the app is at 536 MB
  against Peel's 343 MB (it was ~1 GB).
- The presenter no longer blocks on the GPU: three scanout buffers per panel,
  the blit for frame N is flipped at N+1, and the flip fence is only checked
  (and waited on if needed) before the flip.  The presenter's own work fell
  from ~8 ms to ~0.3 ms a frame, leaving about 7 ms of the 16.7 ms budget for
  the core.  A heavier scene now has headroom; before, core + present was
  already ~17 ms.  The cost is one frame of display latency (~16.7 ms).
- Without `banana-perf performance` both fall: Peel went to 38 FPS with the GPU
  at `powersave`; the app now applies the profile itself (`run.py`), so a start
  from the Apps shelf behaves like a start from the 3DS shelf.

## What could close the gap

- ~~The 512 MiB upload buffer~~: rebuilt at 64 MiB (`patches/0001`,
  `scripts/build-core.sh`), RSS 536 MB; the buffer's own allocation fell to
  1.25 s but the first frame still stalls ~230 ms.
- ~~The per-frame present~~: triple-buffered, pipelined flips
  (`vk_kms.c`), presenter ~0.3 ms.  Rendering the core straight into the
  imported buffer would remove the blit entirely, but libmali cannot export the
  core's image.
- Pipeline/texture first-use stalls (see `issues/0005`).

## Core comparison: old `249b6c5` vs Azahar 2127.1 vs azahar-rf (2026-12, RG DS)

Measured on Mario 3D Land, cooled device, 600 frames, same frontend.

| core | 1x fps / core ms | 3x fps / core ms | notes |
|---|---|---|---|
| old `249b6c5` | **57.4 / 17.4** | **44.7 / 22.4** | final choice |
| Azahar 2127.1 | 43.7 / 22.9 (cold best) | 12.8 / 77.9 | GPU 0.73 ms (texture codec), but CPU slower; 3x blit 47 ms in the Mali driver |
| azahar-rf (fixed) | 36.6 / 27.3 | 44.1 / 22.7 | code cache kept, texture codec kept; still CPU-slower than old |

Findings:

- 2127.1 removed `DynarmicCodeCache` and `fold_read_only_loads` from its
  dynarmic (`a4660158`, no `code_cache.h`). That is the main CPU regression
  (+5.5..13 ms vs old). azahar-rf keeps them (`2522a8b`), so its CPU is closer.
- 2127.1's 3x hits a Mali driver slow path in the frontend's downscale blit
  (47 ms CPU time, unchanged by `VK_FILTER_NEAREST`).
- SmallDrawOutputHash is a minor optimization: on/off differed by 0.2-0.7 fps.
  Its crash (out-of-bounds in `ShaderUnit::WriteOutput`, `reg >= 16`) was fixed
  with a bounds check plus `output_bank{0}`.
- azahar-rf teardown crashed inside `libmali.so.1`; fixed by skipping the Vulkan
  teardown (`NEROLI_SKIP_VK_TEARDOWN=1`), now in `run.py` and harmless for the
  old core.
- Hybrid (2127.1 renderer + old dynarmic/arm) is not viable: the two dynarmic
  trees are incompatible at the source level (`class Block` redefinition in
  `dynarmic/ir/basic_block.h`).

Decision: keep the old `249b6c5` core as the running configuration.

## Minimal GPU port test (old core + RF texture runtime)

Copying only `vk_texture_runtime.{h,cpp}` from azahar-rf into the old core fails
at the first include: `video_core/renderer_vulkan/vk_image_memory.h` is missing.
The RF texture codec is coupled to the RF's whole renderer infrastructure
(`vk_image_memory`, the new device/instance/scheduler abstractions, host shaders,
xxHash, pipeline/texture caches), so porting it means rewriting the old core's
GPU layer, not a small merge. The old core already runs 57.4 fps (1x) and
44.7 fps (3x) with the GPU not being the bottleneck, so the port is not worth it.
