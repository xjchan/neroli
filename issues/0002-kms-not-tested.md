# KMS output with the Mali ICD

## Resolved (2026-12-09, second round)

`vk_kms` ran with the Mali ICD and showed both panels: DSI-2 (top panel) with
the 3DS top screen letterboxed 640x384, DSI-1 (bottom panel) with the 3DS
bottom screen at 640x480.  Frames dumped from the scanout buffers have the
right colours (`artifacts/frame-panel0.png`, `artifacts/frame-panel1.png`),
page flips report `busy=0 timeout=0`, and the frame loop runs at 93–110 FPS.

Three things had to change to get there:

1. **DRM master** had to be taken before the core creates its Vulkan device.
   libmali opens `/dev/dri/card0` at `vkCreateDevice` time and calls
   `drmSetMaster` itself; the frontend's later `drmSetMaster` then gets EBUSY
   and `SetCrtc` is denied.  `kms_open_master()` is now called from `main()`
   before the core is loaded.
2. **No dma-buf export.**  The ICD cannot export: every external-memory query
   returns `VK_ERROR_FORMAT_NOT_SUPPORTED` and `vkGetMemoryFdKHR` leaves the fd
   at -1 (`artifacts/vkexport-mali3.txt`).  It can **import**: a DRM dumb
   buffer imported with `VK_EXT_external_memory_dma_buf` was cleared on the GPU
   (`artifacts/vkimport-mali.txt`).  The presenter now imports two dumb buffers
   per panel and blits into them, so no CPU copy is involved.
3. **Queue ownership.**  The core submits from its GPU worker thread and
   expects the frontend's `lock_queue`/`unlock_queue` to serialize access.  The
   old no-op callbacks raced with the presenter's submit and crashed inside
   libmali once the frame rate rose.  The callbacks are a real mutex now.

The CPU-copy fallback (GPU blit to an image, read back, swizzle into the dumb
buffer) is gone: it cost 87 ms a frame.
