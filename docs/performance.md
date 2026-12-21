# Performance: Neroli app vs the earlier GL frontend

Same handheld (RG DS, BananaOS 0.6.0.1, kernel 7.2.7-banana), same game
(Super Mario 3D Land, 400x480), same clock profile (`banana-perf performance`,
which the menu applies to the 3DS system), 30 s runs, measured from the
frontends' own counters.

## Numbers

| | Earlier GL frontend (Panfrost) | Neroli app (Vulkan core, Mali) |
|---|---|---|
| Title screen | 59.4 FPS (1749 frames / 30.4 s) | 59.0 FPS (1800 frames / 30.5 s) |
| World 1-1 (after A, A) | 59.4 FPS (same pad) | 58.9 FPS (1800 frames / 30.5 s) |
| Core's own report | 60.0 FPS emulation | "last 300 VBlanks in 5.0 s" (60.0) |
| Per-frame CPU | p50 2.85 ms, p99 21.0 ms | core ~9 ms + presenter ~0.3 ms |
| Frames over 33 ms | 3 / 1749 | 7–8 / 1800 |
| RSS | 343 MB | 536 MB (64 MiB upload buffer) |
| First screen | 0.95 s | ~1.9 s (driver load + buffer allocation at 1.25 s) |
| Stability | GL core, Panfrost | no PanVK page fault (that was the PanVK path) |

The earlier frontend's numbers are from its last log (`retro_run p50`, `maxrss`,
`첫 화면`); the app's from `VK_KMS_STATS=1` in the frontend log and the core's
`ReportGpuTime` lines.  The in-game frame dump is `artifacts/play-panel1.png`.

## Verdict

- In this scene both are locked to the 60 Hz panel and both emulate in real
  time.  **The app is not faster than the earlier GL frontend.**
- The earlier frontend still has less per-frame CPU (p50 2.85 ms against the
  app's ~9 ms of core work), and it shows its first frame twice as fast.  The
  upload-buffer rebuild (512 → 64 MiB) closed much of the memory gap: the app is
  at 536 MB against its 343 MB (it was ~1 GB).
- The presenter no longer blocks on the GPU: three scanout buffers per panel,
  the blit for frame N is flipped at N+1, and the flip fence is only checked
  (and waited on if needed) before the flip.  The presenter's own work fell
  from ~8 ms to ~0.3 ms a frame, leaving about 7 ms of the 16.7 ms budget for
  the core.  A heavier scene now has headroom; before, core + present was
  already ~17 ms.  The cost is one frame of display latency (~16.7 ms).
- Without `banana-perf performance` both fall: the earlier frontend went to
  38 FPS with the GPU at `powersave`; the app now applies the profile itself
  (`run.py`), so a start from the Apps shelf behaves like a start from the 3DS
  shelf.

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

## MK7 frame-time trace (2026-12, 0.7.0)

The frontend now has an opt-in trace: `VK_KMS_TRACE=1` collects per-frame
interval, `retro_run`, present/wait/blit, `cpu_only` and the emulation thread's
CPU time, then prints p50/p95/p99 at exit.  `VK_KMS_TRACE_FROM=N` skips the
first N video frames (startup/load).  `NEROLI_HITCHES=1` turns on the core's
own hitch tracker through its exported `SetOverlayEnabled` symbol; it logs the
category that made a frame late (emulated CPU, GPU emulation, texture upload,
readback, compose, ...).

2x/2x, Mario Kart 7, steady race (frames 1200-2399, 1200 frames, no debug log,
texture filter None):

| | p50 | p95 | p99 | mean |
|---|---:|---:|---:|---:|
| frame interval | 16.82 ms | 24.11 ms | 30.37 ms | 18.45 ms |
| retro_run | 16.81 | 24.11 | 30.36 | 18.44 |
| present (wait+blit) | 5.06 | 13.83 | 15.21 | 5.79 |
| main-thread CPU | 11.36 | 20.53 | 26.18 | 11.64 |

- **The p50 is already 60 fps.**  The loss is a tail of 20-30 ms frames, not a
  constant overhead: 281 of 1201 frames were over 20 ms.
- The main thread uses about 90 % of one A55 core; `VulkanWorker` is about
  22 %, `mali-cmar-backend` about 7 %.  The GPU-side threads are not the limit.
- The core's hitch tracker names the tail: most 20-30 ms frames are
  `emulated cpu` with the emulated core **96-98 % busy**; a shorter sequence is
  `gpu readback` (about 8 ms a frame, around 36 s in), and the rest are scene
  transitions (`gpu emulation`, `screen compose`, `off cpu`).
- 1x/1x has the same main-thread CPU tail (p50 10.73, p95 19.74, over20 176/1201)
  and the same 56 fps; resolution and texture filter do not touch it.
- Raising `citra_cpu_clock_percentage` to 125 % made it slightly worse
  (mean 18.48 ms, main-thread CPU 12.27 ms): the game uses the extra guest
  cycles instead of finishing earlier.

Conclusion: on this SoC MK7 in Azahar is limited by emulated ARM11 CPU time on
one host core, not by the Mali GPU or the presenter.  The only large win is
removing the JIT (Pocket Native); settings and resolution changes cannot reach
60 fps at 2x.

### AOT ceiling for MK7 2x (same trace, core hitch summary)

The core's hitch tracker (enabled with `NEROLI_HITCHES=1`) also reports
per-VBlank time by category; the measurement used a local core build with a
`neroli_hitch_summary` export, which the shipped core does not have yet.  The frontend asks for that summary every 64 frames
(`HITCHSUM`), so the window and the divisor match.  Two representative race
windows at 2x/2x:

| window | vblank | cpu | gpu emu | compose | render thr | off cpu | fps |
|---|---:|---:|---:|---:|---:|---:|---:|
| A | 21.6 ms | **10.0** | 8.6 | 0.8 | 1.2 | 0.8 | 47 |
| B | 20.1 ms | **5.0** | **12.3** | 0.8 | 1.2 | 0.7 | 51 |

- The guest CPU is 5-10 ms; GPU command emulation (Pica/HLE on the emulation
  thread) is 8-12.6 ms.  AOT only removes part of the 5-10 ms.
- A realistic 20-30 % AOT saving is 1-3 ms: 56 fps becomes roughly 58, not 60.
  Even a perfect AOT (cpu 0) leaves 13.8-16.6 ms in these windows, so some
  scenes would just reach 60 and others would not.
- Pocket Native's native code is 6.8-7.7 ms for MK7, comparable to Azahar's
  emulated CPU (5-10 ms).  Its advantage is AOT **plus** HLE and a different
  GLES renderer, not AOT alone.
- Verdict: AOT is not a standalone fix for 2x 60.  It is only worth a spike if
  combined with Pica/HLE/compose work; the acceptance test should be p95 below
  16.7 ms on representative scenes, not the average.

## Stage 0: subcategory diagnostics and baseline (2026-12)

The core changes are kept in `patches/0006-stage0-hitch-diagnostics.patch`
(apply it to the vendored core source before building).  The hitch tracker now separates `gpu emu` into nested subcategories: `pica
decode`, `draw setup`, `vertex shade`, `raster submit`, and `gsp hle`; the
existing `textures`, `compose`, `readback`, and `gpu wait` categories remain.
Nested scopes subtract from their parent, so `gpu emu` stays the total and the
new names explain where it went.

Run the reproducible MK7 baseline (three runs, fixed pad sequence,
performance profile, 3000 frames, steady window 2400–3000, p50/p95/p99 +
HITCHSUM):

```sh
sh scripts/build-native.sh
sh scripts/build-core.sh
DEVICE=root@192.168.1.121 sh scripts/bench-mk7-2x.sh
# resolution variants:
TOP=1 BOT=1 DEVICE=... sh scripts/bench-mk7-2x.sh
TOP=2 BOT=1 DEVICE=... sh scripts/bench-mk7-2x.sh
```

The runner copies the locally built core/frontend/pad, leaves the device's
`neroli.conf`, Panfrost and menu restored, writes `artifacts/bench-mk7-2x-<stamp>/run-*.log`,
and renders `report.md` with `scripts/bench-mk7-2x-report.py`.  It waits for the
GPU devfreq node, sets the performance governor, and forces `max_freq` to
800 MHz: without that, a run can start at 200 MHz and look 10 ms slower (one
of the first baseline runs did).

Stage 0 result (3 runs each, same 2400–3000 window):

| setting | p50 | p95 | p99 |
|---|---:|---:|---:|
| 1x/1x | 18.5–19.1 ms | 21.2–23.3 ms | 23.3–25.7 ms |
| 2x/1x | 19.9–20.3 ms | 22.9–23.6 ms | 24.9–25.9 ms |
| 2x/2x | 19.2–19.7 ms | 22.2–22.4 ms | 23.9–24.8 ms |

`run.py` now does the same wait/force before it starts the frontend
(`CV-120 GPU performance max=800000000 cur=800000000`), and restores the saved
`min_freq`/`max_freq`/governor on exit.  Without it an app launch can
occasionally start at the 200 MHz default and lose about 10 ms a frame.

All three settings are about 50–54 FPS in this heavier race window.  2x is not
much worse than 1x, so the GPU is not the main limiter.  A 2x/2x steady window
(frame 2944, run 1) breaks down as: `cpu 5.8`, `pica decode 2.2`, `draw setup
3.1`, `raster submit 5.2`, `compose 1.2`, `render thr 0.9`, `off cpu 0.6` ms;
sum 19.0 vs vblank 19.1.  `vertex shade` and `gsp hle` are zero for this
workload (MK7 uses the hardware vertex path), but the categories are wired.

Stage 0 acceptance passed: three runs of 2x/2x had p50 spread 0.5 ms, p95
spread 0.1 ms, p99 spread 0.9 ms, and the subcategory sum was within 0.4 ms of
the vblank.  The baseline is the reference for stages 1–4.

### Stage 1 first result: state hash cache

`NEROLI_PICA_STATE_CACHE=1` (patch `0007`) caches `PicaCore::TwinState` until a
register, shader-code/swizzle write or register reset bumps its epoch.  A
two-run 2x/2x A/B in the same 2400–3000 window:

| | p50 | p95 | p99 |
|---|---:|---:|---:|
| off (3 runs) | 19.2–19.7 ms | 22.2–22.4 ms | 23.9–24.8 ms |
| on (2 runs) | 19.0–19.2 ms | 21.6–21.8 ms | 23.6–24.0 ms |

The gain is small (about 0.3–0.5 ms) and `draw setup` barely moved, so the flag
stays opt-in.  The sampled frame is visually unchanged; more scene coverage is
needed before enabling it by default.  The next Pica step is the draw/state
merge in task 2.1–2.3, not more hash caching.

### Stage 1 audit: draw sites and index ranges

`NEROLI_DRAW_AUDIT=1` reports per-draw counters every 10 s.  MK7 2x/2x,
steady race:

```text
Draw audit 10s: 126502 draws, site hit 95.9%, index hit 90.9%, scan 9.1%,
invalid 0.0%, vs fail 0.0%, gs fail 0.0%, pipeline fail 0.0%;
lookup 0.002 ms, scan 0.000, vertex array 0.005, shaders 0.000,
draw 0.015 ms a draw
```

Before the fix the same run reported **index hit 0.0 %, scan 100 %**: the
index-range cache never set `has_index_range` after a scan.  The fix records the
range and its generation, so repeated indexed draws reuse it.  Draw-site hits
are already about 95 %, vertex/shader/pipeline failures are zero, and the host
`Draw` call is about 0.015 ms; the remaining `draw setup`/`raster submit` time is
not cache misses.  This makes a speculative draw merge less attractive than
reducing the per-draw work rules/state path or the scheduler submissions.

### Stage 1: where `draw setup` goes

With `DrawRules`/`DrawState` split (patch `0009`), a 2x/2x steady window shows:

```text
draw setup 0.3–0.4 ms, draw rules 3.2–3.4 ms, draw state 0.0 ms,
raster submit 5.6–6.0 ms
```

So almost all of `draw setup` is the work rules.  `NEROLI_WORK_RULES_LOG=1`
gives the per-rule timing every 300 frames:

```text
Work rules, a frame: 514 draws ... left out 256 ...;
'unseen work' ... (1387 ns a draw);
'right eye repeats left' 256 draws (5277 ns a draw);
'right eye's run repeats' ... (130 ns a draw);
'scene drawn twice' ... (234 ns a draw)
```

The repeated-eye rule is doing real work: it leaves out about half the draws
(the right eye's repeat of the left).  Its cost is the per-draw state hash and
uniform comparison, not a cache miss; a global draw merge would not remove it
and would risk ordering.  The next useful step is making that rule's comparison
cheaper or asking it later, not 2.2's generic merge.

### Rejected Stage 1 experiments

- **Legacy right-eye skip** (`RightEyeDisabler` enabled through an experiment
  flag): MK7's command lists were not skipped, the work rules still left out
  about half the draws (508 draws, 251 right-eye repeats), and `unseen work`
  only lost its transfer cost.  The p50 moved from 19.2–19.7 to 18.4–18.9 ms,
  but the rule cost was unchanged; the apparent gain is not from the skip and
  the experiment was reverted.
- **Fast state hash** (hash each state word with `HashCombine` instead of one
  XXH3 per range): `right eye repeats left` went from about 5.3 to 5.0–5.2
  µs/draw, and the frame p50 stayed at 19.8 ms.  State hashing is not the
  dominant part of the rule; the experiment was reverted.
- Conclusion: the repeated-eye rule's cost is the unavoidable per-draw check
  that lets it save roughly half the GPU draws.  Further gains need a cheaper
  comparison that is still exact (for example storing the compared state for
  the first run), or work on the remaining `raster submit` / GSP / readback
  stages; a generic draw merge or another hash tweak is not justified.

### Stage 2 first result: batched GSP register writes

`GSP::WriteHWRegs` now passes a contiguous register block to
`GPU::WriteRegs`: one `WaitIdle` and `NotifyScreenChanged` for the run instead
of one per register, while trigger registers keep their individual wait and
dispatch.  MK7 2x p50 was 19.55 ms (baseline 19.2–19.7), so the per-register
GPU waits were not a measurable frame cost.  The path is structurally cheaper
for titles that write larger blocks; the masked-write path is unchanged.

### Stage 3 audit: what the readbacks are

`NEROLI_READBACK_LOG=1` (patch `0011`) logs each `DownloadSurface`.  In a
55 s MK7 2x run there were 113 readbacks: RGBA4 64x64/32x32 during load, and a
D24S8 8x8 pair in a ~1 s sequence at about 36 s:

```text
Readback D24S8 8x8 scale 2 type 3 @22874D80 ... wait 7.51 ms, encode 0.01 ms
Readback D24S8 8x8 scale 2 type 3 @22874F00 ... wait 0.42 ms, encode 0.01 ms
```

The second read of each pair waits 7.4–7.7 ms; the data is only 320 bytes and
the CPU encode is 0.01 ms.  This is the GPU synchronisation with the queued
frame, not the copy size.  The guest reads the depth because it needs it in
that frame; deferring it a frame (or returning an older copy) would change
game-visible data.  Stage 3's useful work is therefore narrow: look for a way
to issue that small depth readback earlier or batch it, not async dirty-rect
copying.  Dirty/range handling is already in `DownloadSurface` (the interval is
the 8x8 region).

### Stage 5 pre-audit: what a render thread could take

`NEROLI_DRAW_AUDIT=1` also reports per-draw setup pieces (patch `0012`):

| piece | per draw |
|---|---:|
| sync draw state | 0.001 ms |
| framebuffer/surfaces | 0.001–0.003 ms |
| textures | 0.003–0.009 ms |
| LUTs/uniforms | 0.002 ms |

At about 230 draws a frame these add to well under 2 ms; the rest of `raster
submit` is pipeline/command recording and scheduler work.  A Stage 5 render
thread must own the whole draw submission path (state snapshot + command
recording), not one small helper.  With the main thread at ~90 % of one core
and the Vulkan worker at ~20 %, there is CPU headroom for that overlap, but the
snapshot/synchronisation cost has to be measured before committing to 6.1.

### Stage 5 pre-audit: snapshot volume

The draw audit also reports vertex bytes per draw (patch `0013`): MK7 2x/2x
shows about **1.9–3.3 KB a draw**, about 0.5–0.8 MB per frame at ~230 draws.
The register and pipeline state add roughly 3 KB a draw.  At this device's
memory bandwidth a per-draw snapshot is well under 0.2 ms/frame.  So the
blocker is not copying; it is giving a render thread ownership of the
renderer/pipeline/surface caches and guest-memory visibility.

### Stage 5 prototype: snapshot handoff

`NEROLI_DRAW_SNAPSHOT=1` (patch `0014`) copies the registers and pipeline
state per draw into a shared job and records a validation lambda on the
existing `VulkanWorker`.  In a 2x/2x MK7 run the main-side copy took 0.004 ms
and the worker hash 0.003 ms per draw, with zero mismatches; the prototype
duplicated work, so the audit run's p50 rose to ~22.2 ms.  This confirms the
cross-thread data handoff is sound and cheap; it does not yet move rendering,
and the remaining work is the ownership/synchronisation model for the renderer,
pipeline and surface caches.

### Stage 5 prototype: dedicated queue + ownership lifecycle

`NEROLI_RENDER_QUEUE=1` (patch `0015`) adds a worker owned by
`RasterizerVulkan`, started in its constructor and joined in its destructor.
The main thread submits snapshots with sequence numbers; the worker consumes in
order and validates.  MK7 2x: copy 0.004 ms, worker hash 0.001 ms, zero data or
order mismatches, clean teardown, queue capacity 64 never blocked.  The
validation path duplicates work and is not a render path (audit p50 ~22.8 ms).
The remaining 6.1 work is to hand the renderer/pipeline/surface-cache ownership
to that worker; the queue and lifecycle mechanics are now in place.

### Stage 5 result: existing GPU decoder thread enabled

`NEROLI_GPU_DECODER=1` (patch `0016`) turns on the existing GPU command decoder
thread on this non-Android build.  It owns Pica command decoding, work rules,
rasterizer submission and the renderer path; the emulation thread runs guest
CPU and hands over command lists (the Option A model from
`docs/pica-threading.md`).

MK7 2x/2x, 3 runs of 3000 frames:

| run | p50 | p95 | p99 | main CPU p95 |
|---|---:|---:|---:|---:|
| 1 | 16.664 | 17.672 | 28.567 | 12.719 |
| 2 | 16.667 | 18.227 | 29.245 | 12.703 |
| 3 | 16.666 | 19.146 | 30.259 | 12.786 |

That is **60 fps at p50** (baseline p50 19.2–19.7), with the main thread's CPU
p95 down from ~20.5 ms.  The decoder thread does ~13.2 ms of work a vblank and
the emulation thread waits ~6.4 ms for it; `GpuDecoder` and `neroli_bench`
each use about 80–90 % of a core, while VulkanWorker and Mali have headroom.
MK7 1x/1x also held p50 16.666 ms over three runs.  p95/p99 are still above
16.7 ms; the remaining work is decoder throughput and the waits around it
(including the D24S8 readback), plus stress/other-title validation before this
can be the default.

### Stage 6: stale GPU-written pages (2026-12-16)

The gameplay long frames were not the D24S8 readback.  `ReportDecoderWaits` put the
emulation thread's wait at `read of what the gpu writes` (about 8.5 ms a VBlank),
and a new `NEROLI_HAZARD_LOG` diagnostic (patch `0018`) showed it was a **1-byte read
at guest `16E55015`**, not a surface.  The page had been written once by the GPU as
part of a 32 KiB span (`22E54980+32768`, vblank 379); after the first read,
`Disarm()` cleared the shut bit but kept the page's written bit and queued it on
`to_shut`.  Every later hand-over re-shut it, even though no command wrote it again,
so the game's per-frame poll waited for the decoder for the rest of the run.

Patch `0017` clears the written bit after a read that has already waited for the
decoder.  In the original A/B this was opt-in (`NEROLI_READ_CLEAR_WRITTEN=1`); it is
now default on and `NEROLI_READ_CLEAR_WRITTEN=0` restores the old behaviour.  A later command that writes
the page notes it again and re-shuts it.  MK7 slot1, 2x/1x, texture None, decoder
on, actual race (`PAD_MODE=starta`, 3000 frames, trace from 2700):

| read clears written | p50 | p95 | p99 | trace >20 ms | avg FPS |
|---|---:|---:|---:|---:|---:|
| off (runs 12:48–12:54) | 16.631–16.694 | 26.312–26.404 | 26.638–27.206 | 69–70 / 303 | 56.6–56.8 |
| on (three runs 19:38–19:41) | 16.663–16.673 | 17.053–17.077 | 17.141–17.216 | 1 / 301 | 57.3 |

The wait moved from the write hazard to `the vblank` (the normal present wait), and
only one frame of 301 is over 20 ms (a 38 ms game hitch at frame 2739).  The p95 of
17.05 ms is one 60 Hz frame plus wake jitter; the target of 16.7 ms is not formally
met yet.  The 2x/2x and 1x/1x guardrails with the flag were p95 17.098 and
16.838 ms.  Rhythm Heaven and Layton smoke runs (1800 frames) exited cleanly; a
quick-menu save stress with the flag completed (`SAVE: slot 8`, 2.18 s) and the test
slot was removed.

The 3DS screen refresh constant is 59.831 Hz (`268111856 / 4481136`), a
**16.7137 ms** frame, which the short runs' TRACE mean (16.711 ms) matched.  The
30-minute run's steady-state trace mean was 16.668 ms (p50 16.667), about 60.0 Hz, so
this app was not limited by the 59.831 Hz constant.  A hard p95 of 16.7 ms is then
only 0.033 ms above the 60 Hz nominal: it needs essentially no scheduling jitter.
The 30-minute MK7 run (108010 frames, `PAD_MODE=starta`, last 8011 trace frames)
gave p50 **16.667**, p95 **16.937**, p99 18.735; 77 frames were over 20 ms and 1
over 33 ms.  CPU/GPU temperatures peaked at 55.6 / 55.0 °C at 800 MHz, audio had 62
xruns in 1806.7 s (baseline 15–16 in 52 s), and the run exited cleanly; the device
was restored to the menu.  The remaining p95 is wake jitter and occasional hitches,
not the GPU-written-page wait.

Patch 0017 is now default on in the installed core (SHA-256
`57c8b37085e3f88a681b9deb1fa11aeae24a5cd4499d7638aaef492df7f8719c`), with
`NEROLI_READ_CLEAR_WRITTEN=0` as the fallback (one run: p95 26.894 ms).  Three
default-on runs gave p50 16.649–16.666, p95 17.067 / 16.967 / 17.076 ms.  The
installed app with the default on (real launcher and frontend, 1800 frames, slot1,
`starta`, 2x/1x, the user's Bicubic config) measured p50 16.666, p95 **16.809**, p99
16.883 ms over its last 301 frames, with no frame over 20 ms.  The 30-minute stress
used the diagnostic build with the flag on; the shipped core is the same fix without
the diagnostic logging.  The installed frontend is now the current build
(`cd00e694...`); the earlier candidate test used the previous one (`68f91641...`).

The package `dist/neroli-0.1.0-bananaos-aarch64.tar.gz` (SHA-256
`dedd25c90faabb9fbe30fc71ee99e23192f5f700ae42a098c388cd2d4c64445a`) carries the
new core, the current frontend and the candidate-loading `run.py`.  The old core and
frontend are in `/data/banana/neroli/userdata/backup/` (`neroli_vk.c287.so`,
`neroli.before-promotion`); the device was left at the menu with Panfrost restored.
This was the 0017 deployment; LTO later became the default build and installed core
(see below).

The app launcher still accepts `NEROLI_CORE_CANDIDATE` for future candidates (with a
missing/short/non-ELF fallback to the installed core); normal launches use the
installed core.  A real-app candidate test with the previous frontend measured p95
16.825 ms over its last 301 frames.

### LTO-only build (2026-12-16)

`scripts/build-core.sh` defaults to LTO (`LTO=1`; `LTO=0` builds the non-LTO core;
`DEPLOY=0` keeps a build out of deploy).  GCC 14.3.0 / GNU ld 2.43.1 built the
initial candidate in about 16 minutes with two warnings in the unused software
renderer.  The core is **53 MiB instead of 62 MiB**, with `.text` 36.5 MB vs 44.7 MB.

MK7 slot1, 2x/1x, texture None, decoder on, `PAD_MODE=starta`, 3000 frames,
three runs each (artifacts `bench-mk7-2x-20261216-233532` and `...-234619`,
combined report `artifacts/lto-ab-report.md`):

| | p50 ms | p95 ms | p99 ms | main CPU p95 | GpuDecoder CPU |
|---|---|---:|---:|---:|---:|
| non-LTO `57c8b370` | 16.656–16.662 | 17.074 / 17.016 / 16.915 | 17.155–17.270 | 8.432–8.629 | 53.1–54.0 % |
| LTO `e98dec2c` | 16.646–16.671 | 17.064 / 17.007 / 17.049 | 17.117–17.275 | 8.398–8.863 | 53.1–53.4 % |

LTO does not improve p95; the difference is run-to-run noise.  RSS (one
1800-frame run each) fell only from mean 891 to 882 MiB / max 1119 to 1112 MiB.
The real-app candidate gave p95 16.805 ms, and the 2x/2x (17.105), 1x/1x (16.848),
Rhythm Heaven (17.014) and Layton (16.854) checks were all consistent with the
non-LTO core.

The user chose to promote LTO.  The default build is now LTO, and
`dist/neroli-0.1.0-bananaos-aarch64.tar.gz` (SHA-256
`3c838bd0df7b55f88ad8a0425bdd73a5c1c4c8861b9614c4ba66dfb5b336b31d`) was rebuilt.
The rebuilt core `4118dcca...` differs from the validated `e98dec2c...` only in the
embedded build timestamp; `.text`, `.data` and size are identical.  The installed
app with the default LTO core measured p95 **16.812** ms over its last 301 frames
(0 frames over 20 ms, exit 0).  Non-LTO `57c8b370` and c287 remain in
`/data/banana/neroli/userdata/backup/`; the LTO candidate copy was removed.  LTO
still gives no p95 gain, and PGO plus a 30-minute LTO stress are not done.

On 2026-12-17 the runtime core was switched back to the non-LTO `57c8b370` at the
user's request; the LTO build default and `dist/neroli-0.1.0-bananaos-aarch64.tar.gz`
remain as described above.

## azahar-rf CPU port (branch `azahar-rf-cpu-port`, 2026-12-17/18)

Patches `0019-rf-dynarmic-loop-branch.patch` (the two Dynarmic commits from
`rfandango/azahar-rf` `2ac1ae82`) and `0020-rf-instruction-ticks-left.patch`
(from `414db592`) were built into a non-LTO candidate
(`244df8cd2b1111b6c1616963015ca5ff5cb6dd6359424be435892e9b1287cb32`) and compared
with the installed non-LTO baseline `57c8b370` in the same device session.
The self-switch part of `414db592` is already in this core; the memory fast
path from that commit targets a different `MemorySystem` layout and was not
ported.

MK7 2x/1x, texture None, GPU decoder on, `PAD_MODE=starta`, 3000 frames,
trace window 2400–3000, three runs each:

| core | p50 ms | p95 ms | p99 ms | main-thread CPU p95 | GpuDecoder CPU |
|---|---|---:|---:|---:|---:|
| baseline `57c8b370` | 16.671–16.726 | 18.129–19.297 | 29.538–30.382 | 12.459–12.808 | 47.3–48.7 % |
| `0019` + `0020` | 16.661–16.683 | 18.268–19.214 | 29.829–30.012 | 12.114–12.585 | 47.2–47.8 % |

Averages: interval p95 18.71 against 18.66 ms, main-thread CPU p95 12.66
against 12.34 ms (about 2.5% lower), GpuDecoder CPU and GPU work unchanged.
The candidate was the second set of runs and ran 2–3 °C hotter, so the small
CPU difference is at the edge of noise.  Both sets completed all 3000-frame
runs and a 1800-frame Layton smoke run exited 0.

The port is therefore correctness-tested but this A/B does not show a
frame-time gain in MK7 at 2x/1x.  The RF release's 15–21% emulation-thread
figure was not reproduced by this partial port; a full comparison would need
the memory/hand-over work (which does not map to the current core without a
rebase) and CPU-bound scenes/titles.  `0020` has no effect at the default
100% CPU clock.  The new core `244df8cd` is now the baseline for subsequent
A/Bs and is installed on the handheld (2026-12-18); the previous non-LTO
baseline `57c8b370` remains in
`/data/banana/neroli/userdata/backup/neroli_vk.57c8-nolto.so` for restoring.
The default LTO release package has not been rebuilt with the new core.

The absolute p95 values here are from the benchmark harness's 2400–3000 trace
window and are higher than the real-app p95 quoted in the earlier section; the
two sides of this A/B use the same harness.
