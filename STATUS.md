# Status

As of 2026-12-09 (second validation round), BananaOS 0.6.0.1, kernel
7.2.7-banana, Anbernic RG DS.  The app is **Neroli**; the emulator core it
loads is **Azahar**.

## Done

- Driver: EasyCast 0.3.1's `mali_kbase.ko` probes `/dev/mali0`; the Mali ICD
  reports `Mali-G52 29.1.0`, Vulkan 1.3.303.
- Display: `neroli` (source `vk_kms.c`) renders the Azahar core on **both panels** through the Mali
  ICD, at 93–110 FPS (600 frames in 5.4–6.5 s; GPU work 2–4 ms a frame).  The
  frames were dumped from the scanout buffers and checked: top screen
  letterboxed on DSI-2, bottom screen on DSI-1, correct colours
  (`artifacts/frame-panel{0,1}.png`).
- Zero-copy scanout: the Mali ICD cannot export a dma-buf (every external
  memory query says `VK_ERROR_FORMAT_NOT_SUPPORTED`, and `vkGetMemoryFdKHR`
  returns success without an fd), but it **imports** one.  The presenter imports
  the DRM dumb buffers with `VK_EXT_external_memory_dma_buf` and blits into them
  on the GPU; there is no CPU copy.
- Input: a uinput gamepad's A/arrow presses reach the core and move the game
  past the title screen (`artifacts/input-panel0.png`).
- Audio: ALSA opens at 32728 Hz stereo; 390 467 frames written in 11.9 s of run
  time with 0.9 % dropped (`artifacts/kms-audio2.txt`).
- Teardown: the core shuts down cleanly (`Shutdown OK`, exit 0) in every run;
  the hang reported in the first round did not reproduce (three probes, and
  every later run).
- Package: `scripts/make-package.sh` builds
  `dist/neroli-0.1.0-bananaos-aarch64.tar.gz`; `neroli_update.py --setup`
  installs it into `/data/banana/neroli` and writes the tile
  `/data/store/tiles`.  The launcher refuses a module built for another
  kernel (exit 1, no module touched).
- The tile starts the app with no game and shows a two-panel VK picker listing
  `roms/3ds`; A starts the selected game.
- A launch no longer stops after the test harness's 300 frames: with
  `VKTEST_FRAMES` unset the app runs until the Menu button (or Select+Start)
  or a signal, and then shuts the core down cleanly.  Tested with the virtual
  pad: 404 frames, Menu at ~13 s, `Shutdown OK`, exit 0, Panfrost restored.
- The 3DS shelf now starts the app: the installer writes
  `/data/banana/systems.conf` with `[3ds] run = /data/banana/neroli/neroli-3ds
  %ROM%` and the launcher `/data/banana/neroli/neroli-3ds`.  The merged
  `/run/banana/systems.conf` keeps the image's other `[3ds]` keys.  A game
  launched through that path ran with the migrated save directory and exited
  cleanly.  Peel is no longer used; its files and `/data/peel` stay (revert with
  `neroli_update.py --revert-3ds`).
- Peel's saves and system files were copied once into
  `userdata/{save,system}` (no-clobber, marker `.peel-migrated`; 19 new files).

- Controls: the left stick works (the driver reports ±1800 and the app scaled
  it to the ±32767 a libretro core expects; scale from the axis range, checked
  on the device: raw 1800 → 32767).  The right stick is mapped too.  Menu (or
  Select+Start) quits.
- Core rebuilt with a 64 MiB texture upload buffer (upstream 512 MiB, clamped
  to half the heap): RSS 536 MB instead of ~1 GB, buffer allocation 1.25 s
  instead of 1.44 s, FPS unchanged at 59.0.  Patch `patches/0001`, build script
  `scripts/build-core.sh`.
- Performance against Peel: in Mario 3D Land (title and World 1-1, same
  `banana-perf performance` profile) the app runs 58.9–59.0 FPS to Peel's 59.4,
  both real-time; Peel has ~3x the per-frame CPU headroom, somewhat less memory
  (343 vs 536 MB) and a faster first frame (`docs/performance.md`).  The app now applies the
  performance clock profile itself and restores the previous one on exit.
- Presenter: three scanout buffers per panel, the blit of frame N is flipped at
  frame N+1 and its fence is only checked before the flip.  The presenter's own
  per-frame work fell from ~8 ms to ~0.3 ms (60-frame samples: vsync 0.5 ms,
  blit 0.2 ms, flip 0.0 ms), leaving ~7 ms of the 16.7 ms budget for the core;
  one frame of display latency.  In-game 1800 frames in 30.4 s (59.1 FPS),
  8 over 33 ms.
- Frame pacing: the flip wait moved to the next frame (after the core has
  rendered), so the vblank no longer blocks the render.  A 30 s run: 1800
  frames in 30.9 s (58.2 FPS), frames over 33 ms: 15 (0.8 %), over 50 ms: 6;
  the same run before the change was 44.4 FPS with 179/600 over 33 ms.
- The core's Debug log writes (hundreds of KB a second to the card, thousands
  of write syscalls) are filtered out unless `NEROLI_DEBUG_LOG` is set: a run's
  frontend log went from 712 KB to ~23 KB.
- The frame loop no longer calls an extra `vkDeviceWaitIdle` per frame (the
  core already waited on its GPU tick).

- Settings: an in-app screen (BananaDS-style: pause, draw both panels, read the
  pad) opens with Select+Start in a game and Start in the picker; it edits the
  core's libretro variables and the app's screen swap/stretch, saves to
  `userdata/config/neroli.conf`, and answers `GET_VARIABLE_UPDATE` so the core
  re-reads them.  Tested on the device: the screen renders, values change, the
  file is written, the game resumes; picker Start → settings → A → game works.
  The core's SGSR upscaling is left out (it changes the presented layout, which
  the fixed 400x480 split cannot follow).

- Per-screen resolution: the Display section has `分辨率(上)` and `分辨率(下)`
  (`citra_resolution_factor`, `citra_bottom_resolution_factor`).  The bottom
  defaults to 1x; the core learns which render targets are the bottom screen's
  from the display buffers each screen is copied into, renders them at their
  own scale, and keeps the two independent (verified at 1x/2x both ways and an
  in-game 1x → 1.5x change without a restart).  On the Mario title screen,
  2x/1x saves ~2.5 ms of GPU a VBlank over 2x/2x (5.59 vs 8.06 ms); 3x/1x saves
  ~3–4 ms (15.24–19.03 vs 18.21–21.93 ms) and gives ~5% FPS.  See
  `docs/bottom-screen-1x.md`.

- Save states: each game has its own eight slots under
  `userdata/states/<rom-name>-<hash>/`, so a slot no longer belongs to whichever
  game saved last; the old shared slots are moved into the first game's folder.
  A save of the 306 MB state (17–19 MB compressed) fell from 7.1 s to about
  2.5 s: the core serializes into a vector without the 300 MB string-stream copy
  and compresses at zstd level 1 on four workers; load is about 3.8 s.  See
  `patches/0003-fast-save-states.patch`.

- Touch: the bottom panel's touchscreen (event2, Goodix on fe5e0000.i2c) is
  read as RETRO_DEVICE_POINTER and mapped onto the core's bottom screen; the
  core's crosshair cursor follows it (the `Touch cursor` setting).  Verified
  with a virtual multitouch device: the core drew the crosshair at the touched
  point, and the frontend selected the real event2 on the handheld.

- Chinese UI: the settings screen and picker labels/hints/game names are
  drawn with an 18 px 1-bit Noto Sans CJK SC table (`cjk_font.h`, from
  `scripts/make-cjk-font.py`, only the characters the strings use); the
  settings screen's `Language` row still selects the emulated 3DS system
  language.  Dumped on the device: `zh-settings.png`, `zh-picker2.png`.

- Quick menu, BananaDS-style: the function key (Menu/F, BTN_MODE) or
  Select+Start pauses and shows the BananaDS
  layout/palette (two panels, tiles, footer pills) with 继续游戏/保存游戏/读取游戏/
  快捷设置/重启游戏/退出游戏 and a 亮度 row.  Save/Load: 8 slots with a 256x384
  picture (captured from the front buffer) and date, overwrite dialog; 快捷设置:
  音量 (ALSA Master), 亮度 (backlight0/1) and 游戏设置 (the restyled settings
  screen); 重启/退出 dialogs.  Tested with a virtual pad and dumped pages; the
  picker got the same palette.

- i18n: the menu/picker/settings follow BananaOS's `language` (zh-cn → Chinese,
  everything else → English); `NEROLI_LANG` overrides it for tests.  Verified
  on the device: "UI: language zh-cn (zh)" with the system file and the English
  screens (menu, top, quick settings, settings list) with `NEROLI_LANG=en`.

- Menu presentation: the in-game quick menu and the settings screen are
  double-buffered; cursor/page changes use **vsync page flips** between the
  menu's own buffers (same ARGB8888 format), waiting for both panels' events,
  with a SetCrtc fallback if a flip fails.  The first page and the close use
  SetCrtc: the game's buffers are ABGR8888, and this KMS driver would not
  page-flip from those to the menu's ARGB8888 buffers (the menu was drawn but
  never shown, the app stuck paused).  The rounded-card fill is row-wise (AA
  at the corners only).  The picker (pre-game) still uses one buffer with the
  no-modeset present handling.

- Lock: the launcher's stale-lock check used only /proc/<pid>; a lingering
  /proc entry (or a reused PID) blocked every launch with "already running".
  It now ignores zombies and requires the command line to be run.py/neroli.

- Touch in the menus: the bottom panel's touchscreen taps the quick menu's
  tiles/slots/bars/settings rows/the dialogs' buttons, and the settings screen's
  rows (the right half advances, the left goes back).  Verified with the virtual
  touchscreen (a tap on the save tile opened the save page).
- FPS option: `app_show_fps` (帧数显示/Show FPS) draws the frame rate in the top
  panel's corner with the 18 px Pixelify UI font, white on a dark rounded plate
  (readable on bright game content).  The 36 px version was too large.
- Audio: a dedicated audio thread (SCHED_FIFO 10) feeds an 8192-frame ring,
  resamples with a slowly corrected ratio (clamped 0.996..1.004) and writes
  ALSA (32728 Hz, 60 ms, blocking).  NEROLI_AUDIO_DEBUG showed the core's
  production is correct: 204 audio frames/s = 32.6 k samples/s.  The earlier
  "5% short" was the boot window before the audio device opens, not the core.
  The only xruns left are at the game's loading: 0.16 s, 3.07 s, 3.35 s
  against 214 ms load hitches (shader compiles); the remaining 22 s of the
  test had 0 xruns.  The startup target is prefilled with 156 ms of silence;
  a bigger startup buffer (300 ms+) would cover the load hitches at a latency
  cost.  The startup xruns are the load, not the audio pipeline.

## Core experiments (2026-12)

- Old core `249b6c5` remains the best: 57.4 fps at 1x, 44.7 at 3x (cooled).
- Azahar 2127.1: faster GPU (0.73 ms) but slower CPU (code cache removed) and a
  47 ms Mali blit slow path at 3x. azahar-rf: code cache kept, 36.6/44.1, still
  behind the old core at 1x.
- Minimal GPU port (old core + RF `vk_texture_runtime`) fails on the missing
  `vk_image_memory.h`; the texture codec is coupled to the RF's whole renderer
  layer, so it would be a GPU-layer rewrite.  Not pursued.
- RF fixes kept in its tree: teardown skip (`NEROLI_SKIP_VK_TEARDOWN`, default in
  run.py), `WriteOutput` bounds + `output_bank{0}`. See `docs/performance.md`.

## Open

- The switch is on the card: the image still carries `run-peel`, `/usr/lib/peel`
  and the Peel settings in the menu, so a factory-reset card would go back to
  Peel.  Removing them needs the BananaOS source/image change (`issues/0003`).
- One 30-minute run with input and a repeat after reboot (M4).  The `over33`
  counter still counts 4–16 frames over 33 ms at the start of a run (pipeline
  cache build).
- The picker's font is ASCII only: CJK file names show as `?`.
- Touch input is not wired from the touchscreen devices (event1/event2) to
  `RETRO_DEVICE_POINTER`; the core's touch options are set but no pointer data
  arrives.
- Texture-loading hitches: the upload buffer is 64 MiB now, but a first-use
  texture or shader still stalls (the startup frame is ~230 ms); pipeline
  warm-up and the texture-decode path need profiling (see `issues/0005`).
- Saves are isolated under `userdata/save` but there is no migration from
  Peel's save directory.
- The package does not bundle the Mali blobs (ARM EULA).  It borrows them from
  `/data/banana/easycast` or `/data/vendor-gpu/easycast`; a release that carries
  its own driver would need the EULA redistribution question answered
  (`issues/0004`).
- No updater UI and no Store release yet: the catalog entry is a local file
  (`store/catalog-entry.json`).

## Not planned

- Changing the system's default GPU driver permanently.
- Replacing Panfrost for the menu or other emulators.
