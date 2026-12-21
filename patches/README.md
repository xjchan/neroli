# Core changes

The complete core source is the `neroli/rt10` branch of the `azahar-neroli` fork
(a submodule at `third_party/azahar`); its commits are the authoritative record.
The numbered files here document individual changes and are not the complete
diff — the fork contains further changes (including OpenGL renderer and
libretro frontend work) that have no patch file here.

The test core adds two ARM-specific blacklists in
`src/video_core/renderer_vulkan/vk_instance.cpp`:

- `VK_KHR_timeline_semaphore`: the libretro loader can expose the extension
  while the matching entry points are null.
- `VK_EXT_external_memory_host`: the same problem, and without this blacklist
  the first frame crashes at `pc=0`.

These are not a claim that the extensions are broken in libmali generally;
they are disabled because the libretro loader path cannot call them safely.
The exact patch is kept in the core source used for the validation; the next
step is to extract it as a standalone patch once the frontend is settled.

## 0001 — 64 MiB upload buffer

`src/video_core/renderer_vulkan/vk_texture_runtime.cpp`'s
`UPLOAD_BUFFER_SIZE` is 512 MiB upstream (clamped to half the driver's heap);
on the RG DS that made the core's RSS ~1 GB at 400x480.  The app builds with
64 MiB (`patches/0001-core-upload-buffer-64mib.patch`), which brought RSS to
~536 MB and the allocation at start from 1.44 s to 1.25 s.  The core is built
by `scripts/build-core.sh`.

## 0002 — bottom screen at its own resolution

`patches/0002-bottom-screen-resolution.patch` adds
`Settings::values.bottom_resolution_factor` (default 1x, 0 = follow the top
screen), the libretro option `citra_bottom_resolution_factor`, and the cache
side that tells which render targets are the bottom screen's.  The cache
learns it from the rows the game copies into each screen's display buffer
(`PicaCore::regs.framebuffer_config[0/1]`), taking the draw's viewport cut
down by an including scissor into account, so games that draw both screens
into one buffer work too.  The bottom screen's image stays at its own scale
through the display transfer and is sampled into the same place in the
presented frame; the frontend only gained the two settings rows.  See
`docs/bottom-screen-1x.md`.

## 0003 — faster save states

`patches/0003-fast-save-states.patch` cuts the 306 MB state's save from 7.1 s
to about 2.5 s on the RG DS.  `SaveStateBuffer` writes the boost archive into a
pre-reserved vector through a custom stream buffer (no 300 MB `ostringstream`
copy), compresses at zstd level 1 on four workers (`CompressDataZSTDParallel`),
and gives the compressor a quarter-size output buffer instead of
`compressBound`'s 300 MB.  `LoadStateBuffer` takes a span and deserializes from
a stream over the decompressed bytes, without the 300 MB string copy; the
libretro entry point no longer copies the compressed state.  The state format
is unchanged (an ordinary zstd frame), so states from before the change still
load; loading takes about 3.8 s.  `AZAHAR_STATE_ZSTD_LEVEL` overrides the compression level for
experiments.  The frontend puts each game's slots in its own folder.

## 0004-external-shared-font

The core prefers a user-supplied `sysdata/shared_font.bin` (ACG/Chinese or
Korean 3DS font) over the built-in open-source replacement.  Chinese fan
translations otherwise render garbage when they use the system font.

## 0005-cia-install

The libretro core exports `neroli_install_cia()`, which installs a CIA into
the app's emulated NAND.  The frontend calls it for a picked `.cia`; `run.py`
calls it for a `.cia` passed from the 3DS shelf.  Encrypted CIAs are refused.

## 0006-stage0-hitch-diagnostics

Splits the core's `GpuEmulation` hitch time into nested `PicaDecode`,
`DrawSetup`, `VertexShading`, `RasterizerSubmit` and `GspHle` categories, and
adds the `neroli_hitch_summary()` C export the Stage 0 baseline uses.  The
frontend asks the core for that summary every 64 frames (`HITCHSUM`) so the
window and the divisor match.  Purely diagnostic: disabled unless
`NEROLI_HITCHES=1`; no default-path behavior changes.  Apply it to the
vendored core source before building with `scripts/build-core.sh`.

## 0007-pica-state-cache

Opt-in `NEROLI_PICA_STATE_CACHE=1` cache of `PicaCore::TwinState` hashes: an
epoch is bumped by every Pica register write, shader-code/swizzle write and
register reset, so a run of draws with unchanged state reuses the hash instead
of hashing the state registers again.  Default off until the A/B has more
scene coverage; enable it on the benchmark command line.  In the first 2x/2x
runs it moved p50 from 19.2–19.7 to 19.0–19.2 ms with no visible artifact in
the sampled frame, which is small but in the intended direction.

## 0008-draw-audit-index-range

Adds `NEROLI_DRAW_AUDIT=1` counters to the Vulkan rasterizer (draws, draw-site
hits, index-range hits, scans, shader/pipeline failures, and per-draw lookup /
vertex-array / draw time) and fixes the index-range cache that never became
valid: the site now records `has_index_range = true` and the generation after a
scan.  MK7 2x before/after: indexed draws went from 0 % to about 90 % index
hits, scans from 100 % to about 9 %; draw-site hits stay around 95 %, and
vertex/shader/pipeline failures are 0.  The per-draw `Draw` call is about
0.015 ms; the remaining draw-setup time is not cache misses.

## 0009-draw-rule-subcategories

Splits `DrawSetup` into nested `DrawRules` (work rules and the facts they ask
for) and `DrawState` (other per-draw state decisions), and gates the work-rule
coverage/timing log behind `NEROLI_WORK_RULES_LOG=1` when trace markers are off.
MK7 2x/2x measures `draw rules` 3.2–3.4 ms and `draw state` 0.0 ms; the rule
timing shows `right eye repeats left` asks ~5.3 µs a draw and leaves out about
half of all draws, while `unseen work`/`repeat run`/`twin pass` are much
cheaper.  The rules are therefore buying a large GPU saving, not just overhead;
the next target is their per-draw hash/uniform comparison, not a speculative
draw merge.

## 0010-gsp-register-batch

`GSP::WriteHWRegs` now decodes the (at most 0x80-byte) register block into one
`GPU::WriteRegs` call: one `WaitIdle` and one `NotifyScreenChanged` for the run
instead of one per register.  Trigger registers still wait and dispatch
individually, so write ordering is unchanged.  MK7 2x measured p50 19.55 ms
(within the 19.2–19.7 baseline); the register syncs were not a measurable part
of the frame, but the path is structurally cheaper and stays for games that
write larger blocks.  The masked-write path still reads and writes per register.

## 0011-readback-audit

Adds `NEROLI_READBACK_LOG=1`: each `DownloadSurface` logs format, rect, scale,
type, guest range, staging size, GPU wait and CPU encode time.  MK7 2x showed
113 readbacks in a 55 s run: RGBA4 64x64/32x32 during load, then D24S8 8x8
pairs during a short sequence at ~36 s.  The 8x8 pair costs about 7.5 ms of
GPU wait and 0.01 ms of encode; the cost is the synchronisation with the queued
frame, not the copy or encode.  The 2x surface is tiny, so a dirty-rect or
encode optimisation does not help; a same-frame guest read cannot be deferred
without changing when the game gets its depth.

## 0012-draw-setup-audit

Extends `NEROLI_DRAW_AUDIT=1` with per-draw `sync`, `surfaces`, `textures` and
`uniforms` setup times.  MK7 2x/2x: sync 0.001 ms, surfaces 0.001–0.003,
textures 0.003–0.009, uniforms 0.002 ms a draw.  Those setup pieces add up to
well under 2 ms/frame; the rest of `raster submit` is pipeline/command
recording and scheduler work.  A Stage 5 render thread would therefore need to
own the draw submission path, not just one of these small helpers.

## 0013-snapshot-size-audit

Adds the per-draw vertex-array size to the draw audit.  MK7 2x/2x reports
about 1.9–3.3 KB of vertex bytes a draw, roughly 0.5–0.8 MB a frame; copying
that for a render-thread snapshot is well under 0.2 ms at this device's memory
bandwidth.  The register/pipeline state is about 3 KB a draw.  Snapshot volume
is therefore not what blocks Stage 5; the hard part is ownership and
synchronisation of the renderer/pipeline/surface caches and guest memory.

## 0014-snapshot-handoff-prototype

`NEROLI_DRAW_SNAPSHOT=1` copies `Pica::RegsInternal` and `PipelineInfo` per draw
and handed them to the existing `VulkanWorker` through `scheduler.Record`; the
worker hashes the received copy and compares it with the main-thread hash.
MK7 2x/2x: copy 0.004 ms, hash 0.003 ms per draw, zero mismatches.  The
prototype duplicates work, so p50 rose to ~22.2 ms in the audit run; it only
validates the handoff, not a speedup.  The next step is a real render-queue
ownership model, since the data volume and copy cost are not the blocker.

## 0015-render-queue-prototype

`NEROLI_RENDER_QUEUE=1` starts a dedicated queue worker owned by
`RasterizerVulkan` (started in its constructor, joined in its destructor).  The
main thread submits copied draw snapshots with sequence numbers; the worker
consumes them in order and validates the copies.  MK7 2x: copy 0.004 ms, hash
0.001 ms, zero data/order mismatches, clean teardown, no queue backpressure at
capacity 64.  As with 0014 this is a validation path, not rendering: it
duplicates work, so the benchmark p50 is ~22.8 ms.  The renderer state still
belongs to the main thread; moving that ownership is the actual 6.1 work.

## 0016-gpu-decoder-thread

Enables the existing GPU command decoder thread on non-Android builds through
`NEROLI_GPU_DECODER=1`.  This is Option A in `docs/pica-threading.md`: the
decoder thread owns Pica command decoding, work rules, rasterizer submission
and the renderer path; the emulation thread runs guest CPU and hands over
command lists.  The thread has run on Android arm64 but was disabled
elsewhere.

MK7 2x/2x, 3 runs, 3000 frames:

```text
p50  16.664 / 16.667 / 16.666 ms  (60 fps)
p95  17.672 / 18.227 / 19.146 ms
p99  28.567 / 29.245 / 30.259 ms
main-thread CPU p95 ~12.7 ms (was ~20.5 ms)
```

The decoder thread did ~13.2 ms of work a vblank and the emulation thread
waited ~6.4 ms for it; VulkanWorker ~23 % and Mali ~10 % of a core.  MK7 1x
also held p50 16.666 ms.  The frame p50 target is met; p95/p99 are not yet at
16.7 ms, and the existing decoder-thread path still needs stress and the other
titles before it can become the default.

## 0017-read-clears-shut-page

Default on; `NEROLI_READ_CLEAR_WRITTEN=0` restores the old behaviour.  When the
emulation thread reads a page the GPU-decoder thread may write,
`RasterizerFlushVirtualRegion` waits for the decoder and calls `Disarm(..., false)`.
That cleared the shut bit but kept the "written" bit (4) and put the page on
`to_shut`, so every later hand-over re-shut it even when no command wrote it.  After a
read that has already waited, the written bit is cleared as well; a later command
that does write the page notes it anew.  The off/on rows below are the original
opt-in A/B.

MK7 slot1, 2x/1x, texture None, decoder on, playable race (`PAD_MODE=starta`, 3000
frames, trace from 2700):

| | p50 | p95 | p99 | trace >20 ms | avg FPS |
|---|---:|---:|---:|---:|---:|
| off (three runs) | 16.631–16.694 | 26.312–26.404 | 26.638–27.206 | 69–70 / 303 | 56.6–56.8 |
| on (three runs) | 16.663–16.673 | 17.053–17.077 | 17.141–17.216 | 1 / 301 | 57.3 |

The per-frame wait was a 1-byte read at guest `16E55015` (physical `22E55015`) on a
page written once in a 32 KiB GPU span (`22E54980+32768`).  The `ReportDecoderWaits`
line moved from `read of what the gpu writes` (about 8.5 ms a VBlank) to `the vblank`
(the normal present wait).  Frame dumps at 2900 look correct.  The remaining p95 of
~17.05 ms is one 60 Hz frame plus wake jitter, with one 38 ms hitch in the trace
window; 1x/1x and 2x/2x guardrails with the flag were p95 16.838 and 17.098 ms.
Rhythm Heaven and Layton smoke runs exited cleanly.  The 30-minute MK7 stress
(108010 frames, starta input) held p95 16.937 ms over its last 8011 frames, with
CPU/GPU temperatures of 55.6/55.0 °C, 62 audio xruns in 1806.7 s and a clean exit;
the clean candidate (0017 only) then gave p95 16.910 / 17.067 / 17.043 ms in three
3000-frame runs.  The fix is default on in the initial non-LTO core
`57c8b370` (three default-on runs: p95 17.067 / 16.967 / 17.076 ms;
`NEROLI_READ_CLEAR_WRITTEN=0` restored 26.894 ms) and in the later LTO default core
`4118dcca` (LTO gave no p95 gain).  The first package was `dedd25c9`; the current
LTO package is `dist/neroli-0.1.0-bananaos-aarch64.tar.gz` (SHA-256
`3c838bd0...`).  c287, non-LTO `57c8b370` and the previous frontend are kept in
`/data/banana/neroli/userdata/backup/`.  See `docs/performance.md`.

## 0018-read-hazard-log

Opt-in `NEROLI_HAZARD_LOG=1` plus `NEROLI_HAZARD_ADDR=<hex physical address>` for
the investigation that found 0017.  Logs each `ReadGpuWritten` wait (address, size,
PC, old/new bytes, surface/written/watch flags), the GPU write call that touches the
watched address, the hand-over write span that covers it, and when the page is armed
shut or disarmed.  Off by default; no extra per-frame output when not set.  The
diagnostic string can be large (a few lines per frame while enabled), so use it on
short runs.

## 0019 — Dynarmic loop branch optimization (azahar-rf)

Ported from `rfandango/azahar-rf` commit `2ac1ae82` ("Recompiler: a loop's
branch back inline, one branch a turn") and the two Dynarmic commits it
carries: `rfandango/dynarmic` `4eddc54c` and `2522a8b` (the old core's
Dynarmic is at `0b573167`).  The patch changes
`externals/dynarmic`'s A32 arm64 direct translator only, bringing both the
loop-back time check that happens once the branch has been taken and the
one-branch-per-turn code layout.  The RF release notes report fewer cycles in
recompiled copy/fill/scan loops; the local A/B on the RG DS is in
`docs/performance.md`.  The upstream commit's fault-finding additions in
`a32_address_space`/`A32::UserConfig` are not needed for code generation and
were not ported.

## 0020 — instruction ticks left at a non-100% CPU clock (azahar-rf)

From `rfandango/azahar-rf` commit `414db592` ("Emulation thread: slice time at
any clock, self switch, hand-over lock").  `Timing::Timer` gains
`GetInstructionTicksLeft()`: the number of instruction ticks (as AddTicks
counts them) that use up the timer's remaining downcount when the processor
clock is not the console's own.  Dynarmic's `GetTicksRemaining()` and DynCom's
`Run()` use it, so a slice is not cut into a series of short runs at a CPU
clock setting such as 125%/150%/200%.  The self-switch part of the same RF
commit is already present in this core (`ThreadManager::Reschedule`), and the
memory-tracking fast path targets a different `MemorySystem` layout, so only
the tick handling is ported here.  See `docs/performance.md` for the A/B.
