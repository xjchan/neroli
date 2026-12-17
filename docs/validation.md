# Validation

The app now carries both Mali drivers in `runtime/<version>/`: the self-built
kernel module and the ROCKNIX libmali userspace set (the same binaries EasyCast
0.3.1 shipped).  The paths below record the original validation setup, where
the userspace driver was extracted from EasyCast at `/data/vendor-gpu/easycast`;
no EasyCast installation is needed by the current package.

## Environment

- Anbernic RG DS, BananaOS 0.6.0.1 (`/etc/banana/version`
  `0.6.0.1-peeled.v8.1`), kernel `7.2.7-banana`, aarch64.
- Mali driver set (ROCKNIX libmali 20261101/RK3566 g29p1, originally extracted
  from EasyCast 0.3.1 at `/data/vendor-gpu/easycast`; now bundled in the
  package runtime):
  - `mali_kbase.ko` (vermagic `7.2.7-banana SMP preempt mod_unload aarch64`)
  - `lib/libMaliVulkan.so.1`, `lib/libvulkan.so.1`, `lib/mali.json`
  - `libmali.so.1` (the ICD stub loads it).
- Game: `mario land.dec.3ds`; also two other 3DS dumps on the card.

## Driver

After stopping the menu and any Peel game:

```sh
rmmod panfrost
insmod /data/banana/neroli/runtime/<version>/mali_kbase.ko
```

dmesg:

```text
mali fde60000.gpu: GPU identified as 0x2 arch 7.4.0 r1p0 status 0
mali fde60000.gpu: Probed as mali0
```

`/dev/mali0` exists.  The module is also loaded by the app's launcher, which
checks the vermagic first.

## What the Mali ICD can and cannot do

Two probes (`output/vulkan-feasibility/vkexport_test.c`,
`vkimport_test.c`) pin down the external-memory behaviour of this build:

- `vkGetPhysicalDeviceImageFormatProperties2()` reports
  `VK_ERROR_FORMAT_NOT_SUPPORTED` (-11) for every combination of linear/optimal
  tiling and DMA-BUF/OPAQUE_FD handles (formats 37/44).
- `vkGetMemoryFdKHR()` returns `VK_SUCCESS` but leaves the fd at -1.
- **Importing** a dma-buf works: a DRM dumb buffer imported with
  `VK_EXT_external_memory_dma_buf` was cleared on the GPU and all 307 200
  pixels changed (`artifacts/vkimport-mali.txt`).

So scanout is zero-copy on the import side only.  `vk_kms` imports two dumb
buffers per panel, blits the core's 400x480 frame into the next one and
page-flips; the CPU never touches the pixels.

## Display

`vk_kms` with `VK_KMS=1`:

```text
KMS: DRM master
KMS: connector 74 (type 16 id 1) crtc 71 mode 640x480 640x480
KMS: connector 76 (type 16 id 2) crtc 72 mode 640x480 640x480
KMS: panel 0 buffer 640x480 pitch 2560
KMS: panel 1 buffer 640x480 pitch 2560
KMS: ready, 2 panel(s), double-buffered page flip
```

Frame dumps from the scanout buffers, run 600 frames:

```text
frames=600 time=6.43s avg=93.4fps max_frame=246.2ms over33=188 over50=6
KMS: busy=0 timeout=0
```

The top screen is letterboxed 640x384 on DSI-2; the bottom screen 640x480 on
DSI-1.  Pictures: `artifacts/frame-panel0.png` (bottom, "请按A") and
`artifacts/frame-panel1.png` (top, the title screen).

Headless baseline for the same core: 320 frames in 3.01 s (106 FPS), so the
presenter costs a few milliseconds a frame, not the 10 FPS of the CPU-copy
design it replaced.

## Input

A uinput gamepad (`output/vulkan-feasibility/uinput_pad.c`) named
`neroli-test-pad` was opened through `VK_KMS_INPUT`; A presses appear in the
frontend log (`INPUT: code 305 -> down`) and moved the game from the title to
the level select (`artifacts/input-panel0.png`).  The picker responds to
UP/DOWN/A/B (`artifacts/kms-picker-4.txt`, `artifacts/picker.png`).

## Audio

`AUDIO: ALSA default 32728 Hz stereo (nonblocking)`, then

```text
AUDIO: 390467 frames written (11.9 s), 28000 dropped
```

for a 600-frame run: the card accepted the core's output at the right rate.

## Quitting

A real start (no `VKTEST_FRAMES`) keeps running: the Menu button or
Select+Start sets the quit flag, the frame loop ends and the usual teardown
runs.  With the uinput pad pressing BTN_MODE at 13 s:

```text
frames=404 time=7.56s avg=53.5fps ...
KMS: busy=0 timeout=0
Core <Debug> core/core.cpp:Shutdown:1000: Shutdown OK
CV-301 frontend exit status=0
CV-210 Panfrost restored
```

## Performance and controls (second pass)

The left stick was dead because the driver reports ±1800 while a libretro core
expects ±32767 (the core's 15 % deadzone swallowed it).  The app now reads each
axis range with `EVIOCGABS` and scales to ±32767; the right stick (ABS_RX/RY,
now mapped as the C-stick) too.  Device log:

```text
INPUT: axes X -1800..1800 Y -1800..1800 RX -1800..1800 RY -1800..1800
INPUT: axis 1 raw=1800 scaled=32767
INPUT: axis 3 raw=-1800 scaled=-32768
```

Frame pacing: the page-flip wait used to block the render thread for the whole
vblank; it now happens at the next frame, after the core has rendered, and the
extra `vkDeviceWaitIdle` was dropped (the core waits on its own GPU tick).  The
core's Debug log (the bulk of the SD-card writes) is filtered unless
`NEROLI_DEBUG_LOG` is set.

| | before | after |
|---|---|---|
| 600 frames | 13.5 s, 44.4 FPS, 179 over 33 ms | 10.8 s, 55.8 FPS, 13 over 33 ms |
| 1800 frames | — | 30.9 s, 58.2 FPS, 15 over 33 ms, 6 over 50 ms |
| frontend log | 712 KB per run | 22–32 KB per run |
| audio drops | 7.5 % | 0.8 % |

The first frame still takes ~230 ms (pipeline creation) and the 512 MiB upload
buffer takes ~1.2 s to allocate at start (see `issues/0005`).

## Teardown

The first round ended with a timeout kill after 10 frames.  With the current
core every run ends:

```text
frames=300 time=2.78s avg=108.0fps ...
KMS: busy=0 timeout=0
Core <Debug> core/core.cpp:Shutdown:1000: Shutdown OK
Frontend <Debug> citra_libretro/citra_libretro.cpp:retro_deinit:99: Shutting down core...
```

and exit status 0.  Three repeated probes (`artifacts/teardown-probe-*.txt`)
and every KMS run confirm it.  The old hang was not reproduced; see
`issues/0001-teardown-hang.md`.

## Bundled userspace driver (2026-12-17)

The rebuilt package installed on BananaOS 0.7.0 with the self-built kernel
module and the userspace Mali driver inside `runtime/0.1.0/`.  A 10-frame Mario
Kart 7 run logged:

```text
CV-102 driver /data/banana/neroli/runtime/0.1.0
CV-102 module /data/banana/neroli/runtime/0.1.0/mali_kbase.ko
CV-202 mali_kbase loaded from /data/banana/neroli/runtime/0.1.0/mali_kbase.ko
Vulkan: Mali-G52 api 1.3.303
VK_DRIVER: Mali-G52 29.1.0
frames=10 ...
CV-301 frontend exit status=0
CV-210 Panfrost restored
```

The app runtime no longer refers to an EasyCast directory; the same run kept
the menu and Panfrost working after exit.

## Package

`sh scripts/make-package.sh` builds
`dist/neroli-0.1.0-bananaos-aarch64.tar.gz`, now including the self-built
kernel module and the userspace Mali blobs.  On the handheld:

```text
python3 .../neroli_update.py --setup /tmp/neroli-pkg --dest /data/banana/neroli
{"version": "0.1.0", "driver": "/data/banana/neroli/runtime/0.1.0",
 "compat": {"validation": "tested", ...}, "tile": "/data/store/tiles/neroli", ...}
```

The launcher test (`scripts/test-launcher.sh`) and the tile test
(`scripts/test-tile.sh --down`) both end with:

```text
CV-301 frontend exit status=0
CV-210 Panfrost restored
CV-900 done, status=0
```

A module built for another kernel is refused before any module is touched:

```text
ERROR CV-103: the GPU module is built for kernel 6.1.0-bogus, this system runs 7.2.7-banana; update the app after a BananaOS update
exit=1
```

## Restore

The launcher always removes `mali_kbase` and `modprobe`s Panfrost.  The test
scripts also unmount the suspended inittab entry and let the menu come back;
after every run the menu held DRM master again
(`/sys/kernel/debug/dri/0/clients` shows `banana-ui master y`).
