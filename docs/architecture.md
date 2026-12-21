# Architecture

## Runtime layout

```text
/data/banana/neroli/
  current                         version name (text)
  previous                        the version an update replaced
  runtime/<version>/
    run.py                        launcher
    compat.py                     module/kernel check
    neroli_update.py              installer (also the Store's "setup" hook)
    neroli_vk.so                  Vulkan core
    neroli                     native Vulkan/KMS frontend (source vk_kms.c)
    mali_kbase.ko                 self-built Mali kernel module
    lib/                          Mali userspace driver (libmali, ICD, hook)
    assets/                       picker/tile pictures
  userdata/
    save/                         Neroli user directory (NEROLI_SAVE)
    system/                       system files (NEROLI_SYSTEM)
    config/, home/, data/         XDG home for the core
    logs/                         run-*.log and frontend-*.log
```

The app is self-contained: `runtime/<version>` carries both `mali_kbase.ko`
and the userspace driver in `lib/`.  `NEROLI_DRIVER` points the launcher at
another driver directory for development.  The tile lives at
`/data/store/tiles/` (`Neroli.sh` in the shared `gamelist.xml` and `images/`).

## Launch

1. The menu starts the tile; it has already let go of DRM master
   (`ui/src/kms.cpp` hands the panels over and takes them back).
2. `run.py` finds its bundled driver, checks the kernel module's vermagic
   against `uname -r` and that the system is aarch64.  A mismatch stops here:
   no module is touched.
3. `rmmod panfrost`, `insmod mali_kbase.ko`, `/dev/mali0` must appear.
4. The GPU governor is set to `performance` (restored on exit).
5. `vk_kms` starts.  It takes DRM master **before** the core exists: libmali
   opens `/dev/dri/card0` at Vulkan device creation and takes the master
   itself, so a later `drmSetMaster` from the frontend would get EBUSY.
6. Without a game argument, `vk_kms` shows its picker on both panels, reads the
   gamepad directly and passes the chosen path to the core.  The picker lists
   cartridge images only; `.cia` installers are reached through its
   `INSTALL CIA...` row.
7. The core creates its Vulkan device on the Mali ICD; `vk_kms` imports two
   dumb buffers per panel as Vulkan images and blits each frame into them
   (zero-copy, see `docs/validation.md`).
8. On exit `run.py` removes `mali_kbase` and `modprobe`s Panfrost, always,
   including after a failure.

## Core requirements

The libmali Vulkan ICD advertises extensions whose entry points are null in the
libretro loader.  The core must not enable them on ARM:

- `VK_KHR_timeline_semaphore`
- `VK_EXT_external_memory_host`

The current test core has both disabled for `is_arm`.  The external-memory-host
one is required; without it the first frame crashes at `pc=0`.

The core's `context_destroy` / `retro_unload_game` path is used as libretro
expects (context_destroy first in this frontend); it ends with
`System::Shutdown()` and `Shutdown OK`.

## Display

`vk_kms` owns DRM master while it runs and takes it before the Vulkan device is
created.  It finds up to two connected DSI connectors, picks 640x480, and keeps
three imported dumb buffers per panel.  Each frame is blitted on the GPU into a
free buffer (top screen 400x240 fitted into 640x384, bottom screen 320x240
fitted into 640x480) and that buffer is flipped at the *next* frame; the flip
of the previous frame is waited for only after the core has rendered, and the
blit's fence is checked just before its buffer is flipped.  The GPU work is
therefore a frame ahead of the display: the presenter's CPU cost is ~0.3 ms a
frame instead of a queue wait, at the cost of one frame of latency.

The libretro core is paced by this display.  Normally presentation is skipped
when the layout and screen content have not changed, and the frontend only
waits for frames that are presented; if `retro_run` then advances more than one
emulated VBlank per call, the game outruns its real-time audio (a 30 fps
cutscene was measured at about 1.7–1.9x).  The libretro build therefore submits
a frame at every VBlank, duplicates included, so the page-flip wait paces one
emulated frame.  The audio queue is a separate 48 ms target (see
`docs/settings.md`).  The core's samples are produced on that same emulated
clock (realtime audio is off for the libretro build), so the panel/VBlank rate
difference does not accumulate as audio lag.  While the quick menu pauses the
game it closes ALSA and opens it again on resume, so a menu-driven state load
starts from an empty queue.  Loading a save draws a `正在读取` modal on both
panels while `load_slot` blocks, then closes the quick menu on success so the
loaded game resumes directly; slot labels use 今天/昨天 or `MM-DD HH:MM`.

The dumb buffers are registered with `DRM_FORMAT_ABGR8888` (memory R,G,B,A),
matching the core's `R8G8B8A8_UNORM` output, so no CPU copy or channel swap is
needed.  The Vulkan queue is shared with the core's GPU worker thread: the
frontend's `lock_queue`/`unlock_queue` callbacks are a real mutex and the
presenter's submit takes it, otherwise the worker's `vkQueueSubmit` and the
presenter's race.

## Motion

The board's ICM-42607-P sits on i2c-2 at 0x68.  7.2.7-banana has no kernel
driver for it, so the frontend owns the part: it configures it, polls its data
at 100 Hz and answers libretro's `GET_SENSOR_INTERFACE`.  The board mount
matrix (`-X, Y, -Z`) turns the chip's axes into libretro's X=right, Y=up,
Z=toward-the-user frame; the libretro core then converts that to the 3DS
HID's X=left, Y=out, Z=up frame and the accelerometer's gravity sign.  The
gravity path also supports an optional stored level rotation and scale
(`gravity.cal`) plus a left/right flip; the gyroscope keeps its separate sign
conversion.  The Input settings include a live, read-only `体感测试` page showing
the libretro and 3DS accelerometer/gyro axes, the gravity flip, calibration
status and the core's gyro mapping.  The part is powered down when the app
exits.  This needs no kernel or DTB change.

## Failure behaviour

- Kernel mismatch: no module is unloaded or loaded; the log says what to do.
- Module load failure: Panfrost is put back (or left alone) and the launcher
  exits non-zero.
- Frontend crash: its `SIGSEGV` handler prints a backtrace and exits; `run.py`'s
  `finally` restores the driver and the governor.
- No KMS master: the picker reports "no KMS output" and the app exits; the
  frame path logs `SetCrtc: Permission denied` instead of black-screening the
  menu.
