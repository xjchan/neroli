# Azahar-rf performance patch port

Branch: `perf/azahar-rf-patches` (main and core submodule)

Base: `perf/layton-cutscene` at `e5e12e6`, core `b63f90a21`
(Azahar `72d51723c`, whose parent is `249b6c58e`).

The goal is to port selected, useful Azahar-rf changes into this core in small
stages.  The whole Azahar-rf renderer is **not** being replaced: earlier tests
showed that the old core is faster on the CPU and that the RF renderer is tied to
a much newer Vulkan infrastructure
(see [performance.md](performance.md#L55-L82) and
[performance.md](performance.md#L496-L529)).

## Ground rules

- Each stage is built and tested before the next stage starts.
- A stage is one or more small commits.  A stage that regresses can be reverted
  without touching later stages.
- No Android-only feature, run-ahead/latency feature, or 16:9 change is in scope.
- The device is only used for tests when no game is running; the installed app
  is restored after tests.
- The test core is always a candidate; the installed release core is not
  overwritten during development.

## Patch inventory

Compatibility was checked with `git apply --check` against the core at
`72d51723c`.  "Clean" means the patch applies unchanged.  The other patches
conflict with this core or add files that the old renderer does not have.

| Stage | RF commit | Change | Apply | Decision |
|---|---|---|---|---|
| 1 | `946997063a` | reset `frame_index` when the swapchain is rebuilt | clean | include |
| 1 | `b6b716b9e4` | ARM64 PICA shader JIT CALL/RET/END stack handling | clean | include (correctness) |
| 1 | `3aa0b97739` | skip redundant MSAA resolves and tile loads | clean | skip for now: MSAA is off |
| 2A | `1fcb439caa` (part) | filter unreferenced PICA texture units | manual | done (core `3e92ebd6f`) |
| 2B | `1fcb439caa` (rest) | viewport edge coverage, opaque overwrite, mismatched-stride skip | manual | done, no target-scene gain (core `f75698752`) |
| 2D | `b4888ba34c` | separate depth/stencil liveness, depth columns, late depth readbacks | conflicts | pending, lower priority after target-cap result |
| 3 | `7fc69a166d` | GPU-accelerated split tiled TextureCopy; repeated-eye fixes | conflicts | manual port, medium |
| 3 | `29b7472ea5` | GPU format reinterpreters (RG8->D16, RGBA8->D24S8, RGBA4->RGB5A1) | conflicts | manual port, medium |
| 4 | `820d152b51` | prioritize busy cores; cut per-round RunLoop overhead | conflicts | later, CPU-side only |
| 5 | `8e2a23def2` | Vulkan fast-lit/stand-in path | missing files | not now; requires newer renderer |
| 5 | `8ba78c8b54` | direct SPIR-V VS/GS, cached full-coverage stand-in | missing files | not now; requires newer renderer |
| - | `77d07827e3` | RAM-tiered Vulkan memory budget | missing `vk_image_memory` | not applicable |
| - | run-ahead / latency / Android UI / 16:9 | - | - | out of scope |

Already ported before this branch and already tested:
`2ac1ae82` (Dynarmic loop branch) and `414db592` (instruction ticks left).
They did not show a frame-time win in the earlier MK7 2x A/B.

## Stages

### Stage 0: branch and plan (done)

- [x] Commit the current dynamic-resolution and GSP profiling work on its branch.
- [x] Create `perf/azahar-rf-patches` in main and core.
- [x] Add this document.

### Stage 1: low-risk correctness fixes (done)

- [x] Apply `946997063a`.
- [x] Apply `b6b716b9e4`.
- [x] Build the core with `BUILD=build/glcleanup-lto LTO=1 DEPLOY=0`.
- [x] Smoke test Layton slot 2 in the current top-screen configuration.
- [x] Record build and test results below.

These two changes are deliberately chosen first because they apply without
conflicts and do not alter renderer policy.

Result:

- Both patches apply and build in the LTO configuration (build exit 0).
- Core commit: `f259cdcba`.
- Layton slot 2 smoke test: 300 frames, state loaded, exit 0, no crash.
  At top-screen 3x it ran at 11.1 fps because the scene is GPU-bound; this is
  the expected baseline for this test, not a Stage 1 regression.
- The candidate core logged `citra_dynamic_resolution` as unavailable because
  the installed frontend does not yet expose that new variable; this is
  expected during the staged port and is unrelated to the Stage 1 patches.

### Stage 2A: unreferenced PICA texture units (rolled back)

- [x] Add `Pica::TextureUsagePolicy` (`src/video_core/pica/texture_usage_policy.h`).
- [x] Use it in `FrameLiveness::WantsTextureRows`, `SamplesWritten`, and
  `ShouldAllowDraw`.
- [x] Bind null descriptors for hardware-enabled but TEV/bump/shadow-unreferenced
  texture units in `RasterizerVulkan::SyncTextureUnits`.
- [x] Build and smoke test.

Result:

- Core commit: `3e92ebd6f`.
- LTO build: `.work/rf-stage2a-build.log`, exit 0.
- Smoke test: `artifacts/launcher-layton-slot2-stage2a.out`, exit 0;
  slot 2 loaded, 300 frames, no crash.  The scene stayed at 11.1 fps at
  top-screen 3x, the same as the Stage 1 baseline (this scene is GPU-bound;
  texture filtering is not expected to change its frame rate).
- The installed release frontend/core and the device configuration were not
  changed; the test used a candidate core only.
- Rolled back with `45d407636` after the MK7 slowdown investigation: the GPU
  decoder thread was the CPU bottleneck (about 81% of a core at ~31 fps, with
  the GPU only ~3-7 ms busy), and the old pre-Stage-2 MK7 benchmark had much
  lower main-CPU p95.  The patch had produced no Layton GPU gain.

### Stage 2B: viewport coverage and opaque overwrite (rolled back)

- [x] Port `ViewportEdgeCoverage` and the large-mesh exact viewport checks.
- [x] Port the `OnDraw` cover-test condition.
- [x] Build and test the Layton slot 2 scene at top 2x.
- [ ] `GetFramebufferSurfaces` mismatched-stride skip: not ported yet.  Its
  guard is `!ScreensDiffer()`, so the top-2x/bottom-1x test could not exercise
  it anyway.
- [ ] The newer Vulkan Draw self-read check has no equivalent in this older
  renderer path; skipped.

Result:

- Core commit: `f75698752`.
- LTO build: `.work/rf-stage2b-build.log`, exit 0.
- Layton slot 2 at top 2x / bottom 1x (dynamic resolution off), 900 frames:
  - state loaded, exit 0, no crash;
  - 23.4 fps, GPU 41.3-41.9 ms/VBlank;
  - the 8-pass `960x1600` target remained at 21.7 ms and still loads
    colour/depth and stores depth on every pass;
  - this is not a measurable improvement over the pre-Stage-2 baseline for this
    scene.

The viewport/texture policy changes may still help other titles, but they do not
reduce the cost of this particular 8-pass target.  The next high-value experiment
for the Layton scene was therefore target-aware resolution, done in Stage 2C.
Both Stage 2A and 2B were later rolled back (`45d407636`, `07b3fda0f`) after the
MK7 slowdown: they had no Layton GPU gain and the MK7 CPU/GPU-decoder path was
the bottleneck.

### Stage 2C: target-aware resolution cap (done, experimental)

- [x] Add `NEROLI_TARGET_SCALE_CAP` experiment in `GetFramebufferSurfaces`.
- [x] Cap an oversized target's effective scale so that its native maximum
  dimension scaled by the resolution factor stays within the screen's maximum
  dimension multiplied by that factor, with a native-resolution floor.
- [x] Forward the experiment variable through `scripts/test-launcher.sh`.
- [x] Build and test Layton slot 2 at top 2x and top 3x.

The policy only affects targets whose native maximum dimension already exceeds
the corresponding screen's native maximum.  The 480x800 8-pass target is the
case it was written for: at top 2x it stays 480x800 instead of becoming 960x1600;
at top 3x it becomes 720x1200 instead of 1440x2400.  The normal 240x400 targets
still receive the full 2x/3x scale.

Result (dynamic resolution off; bottom 1x):

- Core commit: `cb96db2e7`.
- Top 2x, 900 frames:
  - exit 0, no crash;
  - 52.3 fps (23.4 fps without the cap);
  - GPU 18.5 ms/VBlank (41.3-41.9 before);
  - 8-pass target `480x800`: 5.95 ms (21.7 before).
- Top 3x, 600 frames:
  - exit 0, no crash;
  - 29.0 fps (11.1 without the cap);
  - GPU 30.7-35.6 ms/VBlank;
  - 8-pass target `720x1200`: 12.55 ms.
- The 2x scene is still short of 60 fps because the remaining GPU time is
  about 18.5 ms; dynamic resolution or further reduction of the other GPU work is
  needed after this cap.  The 3x scene needs the same, plus its 3x output path.
- Cap plus dynamic resolution (top 2x, 1800 frames, candidate core and the
  dynamic-resolution frontend): dynamic resolution lowered from 2x to 1x at
  about 12.3 s; from then on it held 60 fps at about 14.9 ms/VBlank.  Overall
  the 1800-frame run averaged 58.4 fps because of the transition period.  The
  8-pass target stayed 480x800 after the dynamic step (the cap's native floor).
- The cap is now a real core setting, `Settings::values.target_scale_cap`,
  exposed through the app as `citra_target_scale_cap` (default off).  The old
  `NEROLI_TARGET_SCALE_CAP` environment variable remains as a test override.
  A config-driven test with the setting enabled reproduced the cap: 900 frames,
  52.4 fps, GPU 18.5 ms, 8-pass target 480x800 at 5.9 ms.

### Stage 2D: depth/stencil liveness (pending)

- [ ] Rebase `b4888ba34c` by hand:
  - add depth/stencil separation and depth-column tracking;
  - keep the current readback path and only add the late-readback parts that can
    be proven safe.

### Stage 3: copy and format conversions

- [ ] Evaluate `7fc69a166d` against the current work rules and Surface copy path.
- [ ] Evaluate `29b7472ea5` against the current format-reinterpreter machinery.
- [ ] Test the same Layton scene and check upload/copy/reinterpret GPU spans.

Each of these can be dropped independently if it depends on the newer texture
runtime or fails to show a benefit.

### Stage 4: CPU scheduler (rolled back)

- [x] Port `820d152b51` to the current RunLoop by hand (busy cores first, bitmask
  priority queues, `AdvanceFast`/`FireDueEvents`, and the signal fast path).
- [x] Measure MK7 at 2x/1x, not Layton 2x.
- [x] Roll back the scheduler and installed core (`9d9ef6dcd`); the source tree
  no longer contains the Stage 4 scheduling changes.

MK7 2x/1x, GPU decoder thread on, late GPU completion off, 3000 frames, two
runs each, before/after the port:

| | p50 | p95 | p99 | main CPU p95 |
|---|---:|---:|---:|---:|
| before | 16.717 / 16.713 | 25.564 / 25.149 | 30.249 / 29.637 | 20.997 / 21.330 |
| after | 16.740 / 16.717 | 24.919 / 24.101 | 28.779 / 27.567 | 21.279 / 21.372 |

With late GPU completion on, the two-run averages were: p95 23.79 -> 23.25 ms,
p99 27.09 -> 25.80 ms, main CPU p95 21.52 -> 21.14 ms; p50 was unchanged at
16.71-16.72 ms.  The gain was small and mostly p95/p99.  After an MK7 slowdown
report the scheduler was rolled back to isolate the live issue; the live trace
pointed at **GPU late completion serialising a GPU-heavy race**, not at the
scheduler.  The scheduler is removed until it can be re-evaluated with a
per-game or automatic late-completion policy and longer multi-title runs.
The Stage 4 test-build revision remains in the save-state compatibility list.

### MK7 start-grid CPU limit (same-scene comparison)

After the Stage 4/2A/2B rollbacks, MK7 still slowed at an eight-kart starting
grid.  The user's slot8 state was loaded on the current core and on the
pre-RF baseline core (`72d5172`); the baseline copy had its save-state revision
patched to an accepted older revision, with no other change.

| core | avg | trace interval mean | GPU ms | decoder thread work |
|---|---:|---:|---:|---:|
| current `45d4076`, app-style early completion (before split-copy fix) | 37.8 fps | 26.27 ms | 10.5 | ~25 ms/VBlank |
| current `0e6bc7fe4`, with the split-copy fix | 59.3 fps | 16.68 ms | - | ~16 ms/VBlank |
| baseline `72d5172` | 37.3 fps | 26.66 ms | 10.6 | 25.37 ms/VBlank |

An earlier measurement of the current core, 33.4 fps, was wrong: the test
launcher passed an empty `NEROLI_LATE_GPU_COMPLETION`, and the core tests only
for the variable being present, so it always enabled late completion.  The app
reads the config (`disabled`) and runs with early completion.  After the test
launcher was fixed to forward a flag only when it has a value, the same state
measures 37.8 fps.  The baseline core predates the late-completion feature, so
its earlier 37.3 fps is an early-completion number as well; the current core is
not slower.  Both are far below 60.  The guest cores were about 14% busy, the
GPU ~10.5 ms/VBlank, and the GPU decoder thread is the CPU bottleneck.

### Toad Circuit start-grid profile

The MK7 Toad Circuit slot8 state (8 racers, first lap) loads at 37.8 fps at 1x
with early completion (the app's `citra_late_gpu_completion = disabled`).  The
emulated cores are only ~14% busy, the GPU is ~10.5 ms/VBlank, and the decoder
thread does ~25 ms of work per VBlank.  Work-rule logging shows why this track
is different:

- Toad Circuit: ~420-450 draws a frame; `right eye repeats left` leaves out
  **0** draws; all work rules leave out 0.
- Another MK7 track: ~430-530 draws a frame; the right-eye rule leaves out
  **174-242** draws, leaving only ~300 to carry out; it holds 54.7 fps average
  and 60 fps for typical frames (`p50 16.69 ms`).

A diagnostic built with `NEROLI_EYE_EXPLAIN` showed the Toad top screen has
left and right eye addresses, but the image transfers only go to left-eye
buffers; no second-eye run reaches the right-eye rule.  There is no right-eye
image to omit.  Disabling the repeated-eye rule with
`NEROLI_KEEP_REPEATED_EYE=1` measured 38.2 vs 37.8 fps under early completion,
so its ~6 us/draw check is not the bottleneck.  Toad's start grid simply has
that many unique draws.

The pre-RF `72d5172` core reached 37.3 fps in this scene, so the original
current core, at 37.8 fps, had no regression to undo.  Rolling back settings or
stages could not bring it to 60.  The cause was found in the decoder phase
profile: besides the ~10 ms of draw/raster work, every frame spent ~10.5 ms on
a GPU-to-CPU readback of a 256x264 RGB565 surface at `0x180F8000` (source
`0x18102F80`).  Its 256x264 image was the top-screen scene at 0x18102F80, which
Mario Kart 7 was copying with a row-unaligned split tiled TextureCopy.

### Toad Circuit fix: GPU split tiled TextureCopy

RF commit `7fc69a166` fixes exactly this case: its message names Mario Kart 7's
`0x18102F80 -> 0x181DED00` split tiled TextureCopy.  The split-copy part was
ported here (SurfaceParams::TrySplitTiledTexCopy and the two-strip GPU path in
RasterizerCache::AccelerateTextureCopy, plus its unit test).  The broad Stage 3
commit also contains exact FrameLiveness mip-size calculations and a
RepeatedEyeRule/OnUnseen coordination change; this branch's older RepeatedEyeRule
does not have the structures those hunks need, so only the split-copy path was
ported.  The `29b7472ea` format reinterpreters were not needed for this case.

Result on the same slot8 state, 900 frames, 1x/1x, early completion, all GPU
features off:

- readbacks: 0 (previously one per frame at ~10.5 ms);
- average: 59.3 fps; trace mean 16.68 ms, p50 16.63, p99 20.55;
- decoder profile: pica decode 2.5, draw setup 0.4, draw rules 1.3, raster
  submit 9.5-9.9, compose 1.5-2.4, render thread 0.3 ms;
- a frame dump at frame 200 shows correct colour and placement on both screens;
  the FPS overlay reads 60.

The other MK7 track stayed at 54.9 fps average with its existing hitches
(p50 16.69), and the Layton slot5 cutscene ran at 59.7 fps (p50 16.67, p99
16.90) with no new errors.  This is the fix for the "only Toad Circuit lags"
report; resolution, right-eye rules and the scheduler are not involved.

Installed on the device at 192.168.5.121 as core revision `0e6bc7fe4`.  The
installed-core check loaded slot8 again: 59.4 fps average, p50 16.64, p99
20.22, no readbacks; the Layton slot5 check on the same core gave 59.7 fps
(p50 16.67, p99 16.91).  The previous core is kept at
`/data/banana/neroli/userdata/backup/neroli_vk.before-splitcopy-192.168.5.121.so`.
The test scripts and documented commands now default to the new address.

### GPU format reinterpreters (RF `29b7472ea`)

The next RF change was ported and installed as core revision `a69919e03`:
GPU reinterpretation for RG8 -> D16, RGBA8 -> D24S8, and RGBA4 -> RGB5A1.
It adds the three fragment shaders, the `BlitHelper` reinterpret passes, and
the `TextureRuntime::Reinterpret` dispatch; the codec unit tests from the
commit were also added.  The previous core revision `0e6bc7fe4` was added to
the save-state compatibility list so states created during the Toad fix test
session still load; the user's slot1 state from that revision loads on the new
core.

The user changed the top screen to 2x during play (the config now has
`citra_resolution_factor = 2` and bottom 1x), and that setting was left alone.
The Toad slot8 re-test on the installed `a69919e03` core at 2x/1x was 56.5 fps
average, p50 17.03, p99 22.77, readbacks 0; the earlier 1x result was 59.4 fps.
Layton slot5 on the same candidate was 59.6 fps.  The new format paths are not
exercised by these two scenes, so they still need coverage from titles that use
RG8->D16, RGBA8->D24S8, or RGBA4->RGB5A1 reinterpretation.

The previous core is at
`/data/banana/neroli/userdata/backup/neroli_vk.before-format-reinterpret.so`.

### RF command-list replay: tested, not kept

The two RF commits `a9c956ba9` (unchanged command lists) and `09f8112fe`
(bottom-screen lists) were ported on an experimental branch
`experimental/rf-replay` to test the top item from the remaining-RF list.
They are large (about 3,300 lines) and the branch lacks their ETC/flat-table
prerequisites, so the port needed adaptation; the newer local page-wait code was
not overwritten.

Toad tests with both replay commits showed no lists being replayed.  The
decoder report said `0.00 not drawn again`, `0 results kept`, with about 3,000
`backed off` runs per 900 frames: MK7's lists in these scenes do not meet the
replay conditions, and the capture/backoff overhead made both scenes slower:

| scene | installed `a69919e03` | replay branch |
|---|---:|---:|
| Toad start slot7 | 59.1 fps | 57.0 fps |
| Toad Lap 2 slot8 | 50.1 fps | 47.2 fps |

The replay port was therefore not installed.  At that point the installed core
remained `a69919e03` and the config was 1x/1x.  The experimental branch is kept for a
future test on a title with genuinely static command lists; it is not a fix for
the current MK7 Lap2 drops.

### Lap 2/3 depth readbacks: partial fix installed (`d858223be`)

The later slot8 (Toad Circuit Lap 2/3, with a transparent effect on the kart)
averaged 50.1 fps (p50 18.07 ms, p99 32.93 ms) on `a69919e03`, with 360 D24S8
8x8 readbacks per 900 frames at 5-6 ms each.  There were two separate triggers,
not just the CPU writes found first:

- a 4-byte CPU write to a dirty depth tile made
  `RasterizerCache::InvalidateRegionWhole` call `WriteBack` to preserve the
  other GPU depth pixels;
- after that was fixed, the per-frame 4-byte CPU read still went through
  `FlushRegion`, which downloaded the same 8x8 tile; the existing depth-late
  path exempted only the one word asked for, while the game visits different
  words in the tile.

The installed fix does both parts:

- `RasterizerInterface::CpuDepthWrite` merges a small (4-byte, or two-pixel
  8-byte) CPU write into a cached tiled, unscaled D24S8 depth target as one
  GPU pixel upload.  Other pixels of the GPU depth image are kept; unsupported
  shapes fall back to the original invalidate/writeback path.  The memory
  write paths pass the new data through `RasterizerFlushVirtualRegion`.
- Depth reads that repeat every few frames are registered late for their whole
  small tile, not for just the one word read this time.  This is now on by
  default; `AZAHAR_VK_LATE_DEPTH=0` turns the depth-late path off.  The old
  env-only default is gone.

Results at 1x/1x with the final core (`d858223be`), app-style early completion
and late GPU completion off:

| test | before `a69919e03` | with fix |
|---|---:|---:|
| 900-frame Lap2 average | 50.1 fps | 54.4 fps (same run: 6 readbacks) |
| 3000-frame Lap2 average | - | 55.8 fps |
| Toad start slot7 | 59.1 fps | 59.3 fps |

The remaining frame time is the core's own CPU work (~18.4 ms), so this is not
a stable 60: p95 is still about 33-34 ms and some frames still miss a VBlank.
The 40-fps readback stalls are what was addressed; reaching stable 60 in this
effect needs CPU/decoder work, not another readback change.

Visual comparison with `VK_KMS_DUMP` at frame 180 of the same save state:
panel0 is byte-identical; panel1 differs only in 209 HUD pixels' alpha channel
(the RGB is identical), with no scene-colour differences found.  The fix uses
one-frame-late depth values for the periodic depth reads, so a title that
depends on same-frame depth reads is the main risk to watch.

The old core is at
`/data/banana/neroli/userdata/backup/neroli_vk.before-depth-pixel.so`.
The installed core is `d858223be`; save states from `a69919e03` are accepted.
The config is unchanged at 1x/1x and the user's slot8 was not modified.

### CPU/decoder next step: profile and retried RF options (no new install)

After the depth fix, a decoder profile on Toad Lap2 with `d858223be` shows the
remaining limit is per-draw submission, not readback: pica decode 2.6 ms, draw
setup 0.4, draw rules 1.4, **raster submit 10.1**, compose 1.0, render thread
0.8 ms a VBlank (600 frames; the profile itself adds some overhead).  The draw
audit adds 452.7 draws a VBlank, 96.0% site hits, 89.6% index hits and no
pipeline failures; lookup costs 0.002 ms, vertex array 0.005 and Draw 0.016 ms a
draw, about 23 us a draw.  The work rules omit no draws in this scene, so the
cost is the per-draw state/command-recording path itself.

RF's remaining CPU-oriented options were retried, none worth installing:

| trial | result on Toad Lap2 | outcome |
|---|---|---|
| reapply Stage 2A/2B (`experimental/rf-stage2ab-retry`) | 45.1 fps, p50 22.6 ms, core 22.1 ms vs 54.4 fps | large regression; not installed |
| pin the decoder thread to CPU1 (`NEROLI_PIN_THREADS=1`) | 47.5 fps, core 21.0 ms | worse; not installed |
| existing `NEROLI_PICA_STATE_CACHE=1` | 55.0 fps, p50 18.39 ms vs 54.4 fps, 18.46 ms | about +0.5 fps; stays opt-in |
| command-list replay (earlier) | no lists replayed | not installed |

CPU frequency during play on the schedutil governor was 1876 MHz average against
1992 MHz maximum, so a performance governor would not leave much headroom.
The remaining 10 ms is Vulkan/state submission on the decoder thread; cutting it
needs a larger change (Stage 5 render-thread ownership of draw submission, or
fewer draws), not another small RF patch.

The installed core remains `d858223be`; the config and save states were not
changed.  The Stage 2A/2B re-test is kept on
`experimental/rf-stage2ab-retry` only as a reference.

### General decoder optimization plan (not needed for Toad after the fix)

This plan was written before the split-copy readback was identified.  Toad is
now at ~59-60 fps with the fix above; the plan remains for other CPU/decoder
bound scenes.  It targets the decoder's ~25 ms in general.

0. **Measure the decoder phases on this state.** Add per-phase timers on the
   decoder thread for PICA decode, draw setup, work rules, rasterizer submit,
   Vulkan command recording, and blocking waits.  The existing decoder report
   only gives the total (~25 ms) and shows the emulation thread usually waiting
   for the vblank.  This decides whether the work is CPU or waiting on Vulkan.
1. **Cut per-draw work (low risk, first).** Extend the existing draw-site cache
   to cache the complete decoded draw state/pipeline/descriptors for unchanged
   guest pages, and avoid rebuilding the same state every frame.  Validate with
   page tracking and fall back when a command list or its data is written.  A
   cached static command list (decoded draw list, invalidated by page writes)
   is the larger version of the same idea.  Also test the existing PICA state
   cache and thread pinning.  Expected: 10-20%; not enough for 60 alone.
2. **Move raster submission off the decode thread (optional).**  Feed
   immutable draw packets from the decoder to a second worker that records and
   submits Vulkan commands, with fences/ordering for memory and state changes.
   The Vulkan worker already exists; the new part is the ownership and ordering
   model for render state, descriptors, and command buffers.  Target the
   decoder at <=16.7 ms; this is what can plausibly reach 55-60 fps.
3. **Validate** the Toad start grid and a full race, the other MK7 tracks, the
   Layton cutscene, save-state compatibility, and thermals.  Keep early
   completion on; late completion must stay off.

Resolution, GPU settings, and Stage 4/2A/2B did not address this; the right-eye
rule was also not the cause of Toad's readback.  Do not start the parallel-worker
step for Toad without another scene that still needs it.

### Stage 5: newer shader pipeline

The stand-in and direct-SPIR-V changes (`8e2a23def2`, `8ba78c8b54`) need the new
renderer files.  They remain a separate, much larger project and are not part of
this branch for now.

## Validation

The Layton slot 2 scene is the primary test:

- top screen: 2x and 3x (bottom stays 1x);
- dynamic resolution: off and on;
- capture `Render passes`, `Pipelines`, `Host GPU`, and hitch summary lines;
- confirm the known 8-pass target timings (`480x800` at internal 1x,
  `960x1600` at 2x) and any changes;
- check the same save state remains loadable and rendering unchanged.

Regression checks:

- core build succeeds in LTO mode;
- frontend unchanged unless a stage explicitly needs a setting;
- one fast Layton smoke run in the previous top-screen mode;
- no new failures in the core's own tests available in `build/glcleanup-lto`.

## Log

### Stage 0

- Commits made:
  - core: `a78046e48` Add libretro dynamic resolution
  - main: `a82f068` Add dynamic resolution setting
  - core: `b63f90a21` Add GSP hitch subcategories for profiling
  - main: `e5e12e6` Forward hitch profiling environment
- Patches checked but not applied yet: `946997063a`, `b6b716b9e4`.

### Stage 1

- Applied `946997063a` and `b6b716b9e4`; core commit `f259cdcba`.
- LTO build: `.work/rf-stage1-build.log`, exit 0.
- Smoke test: `artifacts/launcher-layton-slot2-stage1.out`, exit 0,
  300 frames and slot 2 loaded.

### Stage 2A

- Applied the texture-usage policy part of `1fcb439caa`; core commit `3e92ebd6f`.
- LTO build: `.work/rf-stage2a-build.log`, exit 0.
- Smoke test: `artifacts/launcher-layton-slot2-stage2a.out`, exit 0,
  300 frames, slot 2 loaded, no crash.

### Stage 2B

- Applied the viewport edge coverage part of `1fcb439caa`; core commit
  `f75698752`.
- LTO build: `.work/rf-stage2b-build.log`, exit 0.
- Layton slot 2 top 2x test: `artifacts/launcher-layton-slot2-stage2b.out`,
  exit 0, 900 frames, no crash.  GPU 41.3-41.9 ms/VBlank, 23.4 fps; no gain
  over the pre-Stage-2 2x result.
- Device configuration was restored to top 3x after the test.

### Stage 2C

- Added the env-gated target-aware cap; core commit `cb96db2e7`.
- Top 2x test: `artifacts/launcher-layton-slot2-target-cap.out`, exit 0,
  900 frames, 52.3 fps, GPU 18.5 ms/VBlank, target 480x800 at 5.95 ms.
- Top 3x test: `artifacts/launcher-layton-slot2-target-cap-3x.out`, exit 0,
  600 frames, 29.0 fps, GPU 30.7-35.6 ms/VBlank, target 720x1200 at 12.55 ms.
- No crash; the device was left with the original top-3x setting and installed
  release core/frontend.
- Exposed as a setting (core commit `bdaf3b24e`); verified through the config
  path (`citra_target_scale_cap = enabled`) and the app setting row.  The
  installed test build was left enabled for the user to try; the original
  frontend/core were backed up on the device.
- Cap + dynamic test: `artifacts/launcher-layton-slot2-target-cap-dynres.out`,
  exit 0, 1800 frames, overall 58.4 fps; dynamic lowered at 12.3 s and then held
  60 fps at 14.9 ms/VBlank.  Device frontend/config restored afterwards.

### Target-cap multi-title survey

Top 2x, bottom 1x, target cap **off**, one save-state snapshot per title, 600
frames (Xenoblade 302 frames).  The target sizes are the largest targets in the
last reported render-pass window.

| title | top render target(s) at 2x | GPU ms/VBlank | fps | cap would trigger? |
|---|---|---:|---:|---|
| Layton slot 2 | 960x1600 (8-pass), 480x800 others | 41.3-41.9 | 23.4 | yes |
| Mario Kart 7 (earlier logs) | 480x800, 240x320 | ~6-7 | CPU-bound | no |
| Mario 3D Land slot 1 | 480x800 many targets | 9.0-11.4 | 55.3 | no |
| KBB slot 1 | 480x800 | 7.7 | 59.2 | no |
| Xenoblade slot 1 | 256x400, 256x800 | 9.0 | 48.2 | no |

The other titles' targets are normal 240x400-native targets scaled to 480x800
at top 2x, so the 400-maximum native rule does not cap them.  Layton is the only
sampled title with a native target whose maximum dimension (800) is already
larger than the top screen's native maximum (400).  The cap is therefore a
title-specific optimization, not a replacement for dynamic resolution.  Saves
were backed up before the survey and restored afterwards.

### Output resolution cap at 3x (optional, restart)

At 3x the internal render targets can already be down to 1x while the final
presented image stays at 3x (1200x1440) and the frontend's downscale blit is
still lifting 3x data.  Added `citra_output_resolution_cap` (app row
`输出上限 2x (重启)`): it caps only the final output layout at 2x, leaving the
internal render scale untouched.  Top 3x / bottom 2x, dynamic resolution, target
cap and late GPU completion on, Layton slot2, 1200 frames:

| output cap | avg | GPU ms/VBlank | KMS blit |
|---|---:|---:|---:|
| off | 52.9 fps | 17.26 | 5.63 ms |
| 2x | 56.2 fps | 16.01 | 4.13 ms |

The internal target sizes are identical in both runs.  It is still short of
60 fps; the setting is opt-in because it lowers the final output sharpness at
3x and requires an app restart.  The current test build is installed with the
cap enabled for trying.

### Dynamic resolution response speed

The governor's windows are now bounded by elapsed time (250 ms, with at least
two VBlanks), not only by 30 VBlanks.  A slow scene still adds its GPU time, but
no longer needs 30 slow frames before judging it.  The lowering confirmation is
two windows and the settling period one window; raising keeps its longer
confirmation and hysteresis.  Tests used Layton slot2, top 3x/2x, bottom 2x,
target cap and late GPU completion on.

| setting | old lowering | new lowering | old avg | new avg |
|---|---|---|---:|---:|
| top 3x | 3x->2x at 9.34 s, 2x->1x at 14.03 s | 7.08 s, 11.78 s | 51.6 fps | 53.3 fps |
| top 2x | 2x->1x at 12.43 s | 7.00 s | 56.8 fps | 58.1 fps |

The slot2 state load takes about 3.7 s and finishes near 9.7 s.  At top 3x the
remaining 2x->1x step now comes about 2.0 s after the load, versus 4.3 s before;
at top 2x the drop now happens before the load finishes.  The faster response can
therefore lower during the title/load period when that period is GPU-heavy, and
may take a moment to raise again.  Raising remains conservative to avoid
oscillation.  The test-build revisions `e620edfe` is accepted for save states in
the next build.

### Layton slot5 cutscene transition (CPU-bound, not GPU)

Reported after loading slot5 and pressing A into the next cutscene.  The test
used top 2x/bottom 2x, target cap on, dynamic resolution off, and A every ~1.6 s;
the cutscene's GPU work was only about 2 ms/VBlank.

- Early GPU completion was the bottleneck: the emulation thread spent about
  7.5 ms/VBlank copying command snapshots at hand-over (`GspSubmitPrep`).
  Host throughput fell to 52.1 fps, the hitch summary showed 18-23 emulated fps,
  and trace interval p95 was 31.8 ms.
- `citra_late_gpu_completion=enabled` (the game is told a command is done only
  after the decoder has finished it) raised host throughput to 59.8 fps with
  trace p99 20.2 ms.  The cutscene's own content updates at 24 fps, so the
  unique-frame rate stays 24; the host presentation is now 60 Hz.
- On the GPU-bound slot2 scene at the same settings, early vs late completion
  was 50.0 vs 50.3 fps (GPU 19.6 ms both): no regression there.
- Added as a setting and installed enabled for the user; target cap remains on.
  Save-state compatibility now accepts the test-build revisions `cb96db2e7` and
  `bdaf3b24e` so the states on the card still load after the core changes.
