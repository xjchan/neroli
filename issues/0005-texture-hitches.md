# Texture and shader hitches, and the 512 MiB upload buffer

## What shows up

- The first frame after a start takes ~230 ms (pipeline creation), and a new
  material or area still stalls while textures and shaders are first used.
- `vk_kms` reported a 512 MiB "Upload buffer" at startup
  (`vk_texture_runtime.cpp`: `UPLOAD_BUFFER_SIZE = 512_MiB`), clamped to half
  the driver's heap.  It took ~1.2 s to allocate and the process's RSS was
  ~1 GB (the device has 3 GB).  Rebuilt at 64 MiB: RSS 536 MB, allocation
  1.25 s.
- The core logs every HLE call at Debug; that was hundreds of KB a second of
  unbuffered writes to the SD card, sharing the card with the ROM reads.

## What was done

- The frontend drops Debug log lines (unless `NEROLI_DEBUG_LOG=1`): 712 KB →
  ~23 KB for a run.
- The page-flip wait no longer blocks the render thread through the vblank, and
  the redundant `vkDeviceWaitIdle` was removed: 44 → 58 FPS, frames over 33 ms
  down from 44 % to 0.8 %.
- Audio drops went from 7.5 % to 0.8 % with the shorter stalls.

## What is left

- ~~Smaller upload buffer~~: done at 64 MiB (patch `patches/0001`, build
  `scripts/build-core.sh`).  RSS 536 MB; the remaining ~230 ms first-frame
  stall is not the buffer allocation.
- **Pipeline warm-up**: the core's pipeline cache is on disk and warm runs are
  better, but a first visit to a new area still compiles.  A pre-warm pass
  (draw the game once) or a bigger cache would help.
- **Presenter**: done (triple-buffered, pipelined; ~0.3 ms a frame, one frame
  of latency).
- **Texture decode**: profile `vk_texture_runtime`'s decode path on the Mali
  driver (GPU decode vs CPU) before changing anything.
- **Touch**: no `RETRO_DEVICE_POINTER` data is sent today, so the 3DS
  touchscreen does not work; the touch devices are event1/event2 (Goodix, one
  per panel).
