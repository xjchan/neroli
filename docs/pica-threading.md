# Pica / renderer threading ownership and sync

Status: Option A implemented via the existing GPU decoder thread (`NEROLI_GPU_DECODER=1`) on 2026-12-14; p95/p99 and multi-title validation still open.  Evidence:
MK7 2x/2x main thread 85–92 % of one A55 core, `VulkanWorker` 18–22 %,
`mali-cmar-backend` 7–8 %.  `raster submit` is ~5.2 ms/frame; `draw rules`
~2.9 ms; `cpu` ~5.8 ms; `pica decode` ~2.2 ms.

## Current threads

| thread | owns / does |
|---|---|
| main emulation (`neroli_bench`) | guest ARM11, kernel/HLE, Pica command decode, work rules / FrameLiveness, `RasterizerVulkan::Draw`, `scheduler.Record` capture |
| `VulkanWorker` | executes recorded lambdas into command buffers, flushes/submits; already does the actual command-buffer recording |
| `mali-cmar-backend` | Mali driver / GPU work |
| audio worker | audio decode/output |

The important consequence: `scheduler.Record` **already** executes command
recording on `VulkanWorker`.  Stage 5.0 as "move only recording/submission"
is therefore mostly already true; the 5.2 ms left on the main thread is the
setup and state/cache work around `Draw`, not the `vkCmdDraw` call itself.

## Ownership inventory

| object | current owner / users | what a render thread would need |
|---|---|---|
| `Pica::RegsInternal`, `PicaCore` | main; guest writes, work rules and Draw read | a stable per-draw snapshot before handoff; guest can write the next command while the worker draws |
| `WorkRules` / `FrameLiveness` | main; stateful across draws and frames | stay on main until command-list boundary is moved; cannot be shared |
| `PipelineCache` | main; shader selection, pipeline binding, descriptor sets; background shader workers | must move to the render thread or be locked; `UseFragmentShader` / `BindPipeline` cannot race with the guest |
| `RasterizerCache` / `Surface` | main; validation, uploads, downloads, GPU writes tracked in the cache | render thread needs safe surface lifetime and visibility; reads/writes must be fenced |
| `RenderManager` / renderpass cache | main while recording | must be owned by the same thread that records the command buffer |
| `Scheduler` / command chunks | main calls `Record`; `VulkanWorker` executes | `Record` has one writer; moving it means the main thread must not record concurrently |
| `StreamBuffer` / stream mappings | main maps and copies vertex/uniform data | a snapshot copy or a fence before worker reuse; worker consumes mapped data |
| `GuestMemory` | guest CPU and host GPU both read/write; in-place vertex reads | memory visibility/fences; CPU reads of GPU-written data must wait |
| `VkFrame` / compose / present | main/presenter path | stays outside a Pica render thread initially |

## Synchronisation points that must be preserved

1. **GPU register writes / triggers**: `GPU::WriteReg` waits via
   `WaitIdle(WaitReason::Register)`; command-list, fill and transfer triggers
   are dispatched with `RunOnGpuThread`.
2. **Command-list completion**: GSP completion/interrupt timing must still tell
   the guest when the GPU has consumed a list.
3. **Guest-memory visibility**: `RasterizerCache::FlushRegion`,
   `ValidateSurface`, `WaitForDataInPlace`, and the `GpuRead` path.
4. **Readback**: `DownloadSurface` → `Surface::Download` → `scheduler.Finish`;
   MK7's D24S8 8x8 readback waits 7.4–7.7 ms for queued GPU work and is
   consumed by the guest in the same frame.
5. **Frame boundary**: `TickFrame`, `scheduler.WaitWorker`, VBlank, display
   transfers, and `FreeRetired`.
6. **Teardown**: worker join, command pools, and renderer/cache destruction;
   `VK_KMS` still has no safe teardown path on this device.

## What 6.1 can and cannot move

- Moving only the `Draw` command recording is not useful: that already runs on
  `VulkanWorker`.
- Moving only the `Draw` setup without the caches would race with the main
  thread's texture/surface/pipeline work.
- A real win requires one of:
  - **A. Move the whole GPU path** (Pica decode or at least all draw
    submission and cache operations) to the render thread, with the main thread
    sending command-list snapshots; or
  - **B. Move `PipelineCache` + `RenderManager` + `Scheduler` ownership** to a
    render thread and keep the surface cache on main with an explicit handoff
    protocol; this is a split ownership model and needs a fence per surface.
- Option A is the cleaner model and matches Pocket Native's GPU-thread shape;
  option B is a smaller code move but has more cross-thread surface lifetime
  rules.

## Recommendation

Do not enable `NEROLI_PICA_THREAD` as a default.  Treat 6.1 as a **larger GPU
path threading project (option A)**, not as a "pure recording" change.  The
pre-audits show copy cost is cheap (regs/pipeline ~0.004 ms/draw, vertex bytes
~1.9–3.3 KB/draw), so the project is limited by correctness work: cache
ownership, guest-memory visibility, readback and command-list completion.

Go/no-go target remains MK7 2x p95 ≤ 16.7 ms with 1x regression, no new
faults in Rhythm Heaven/Layton, and a clean `NEROLI_PICA_THREAD=0` fallback.


## Result: 2026-12-14

The existing GPU command decoder thread (`GpuDecoder`) was already the Option A
architecture used on Android.  Enabling it with `NEROLI_GPU_DECODER=1` gives:

```text
MK7 2x/2x, 3 runs: p50 16.664/16.667/16.666 ms, p95 17.672/18.227/19.146 ms,
                    p99 28.567/29.245/30.259 ms, main CPU p95 ~12.7 ms
MK7 1x/1x, 3 runs: p50 16.666 ms, p95 17.377-18.134 ms
```

The decoder thread does ~13.2 ms of work a vblank and the emulation thread
waits ~6.4 ms for it.  Both are near a core; VulkanWorker (~23 %) and Mali
(~10 %) have headroom.  The median is 60 fps at 2x; the remaining p95/p99
comes from decoder-thread variability and waits (including readback).  The
thread is opt-in until 6.2 stress and the other titles pass.
