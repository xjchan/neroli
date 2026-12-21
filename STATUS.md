# Status

As of 2026-12-17, BananaOS 0.7.0, kernel 7.2.7-banana, Anbernic RG DS.  The app
is **Neroli**; the emulator core it loads is **Azahar**.

## Done

- Driver: the self-built `mali_kbase.ko` from Rocknix `mali_kbase` commit
  `39da994` (runtime PM disabled; the runtime-PM-on build fails probe on this
  device) probes `/dev/mali0`; the bundled ROCKNIX/EasyCast 0.3.1 userspace
  libmali reports `Mali-G52 29.1.0`, Vulkan 1.3.303.  The installed runtime uses
  this self-built module; see `docs/mali-kbase.md`.
- Self-contained driver set (2026-12-17): the package now bundles the Mali
  userspace driver in `runtime/<version>/lib/`, including the Vulkan loader,
  the Rocknix libmali hook and the EGL/GBM/GLES wrappers, and carries the Mali
  EULA and notices.  `run.py` and `neroli_update.py` no longer search the
  EasyCast paths.  The hook source is in the source package under
  `third_party/mali-hook/`; the package still uses the self-built kernel module.
  A 10-frame Mario Kart 7 run after installing this package loaded the module
  and libmali from `runtime/0.1.0/`, logged `VK_DRIVER: Mali-G52 29.1.0`, exited
  0 and restored Panfrost and the menu; no EasyCast path appears in the run.
- Driver validation: with the self-built module, a 10-frame Mario Kart 7 test
  rendered through `VK_DRIVER: Mali-G52 29.1.0`, exited 0 and restored Panfrost;
  the installed app's run log shows `CV-102 module` and `CV-202` at the runtime
  `mali_kbase.ko`.  Logs are in `artifacts/mali-kbase/validation/`.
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
  launched through that path ran and exited cleanly.  The earlier 3DS frontend
  is no longer used; its files and old data stay.

- Controls: the left stick works (the driver reports ±1800 and the app scaled
  it to the ±32767 a libretro core expects; scale from the axis range, checked
  on the device: raw 1800 → 32767).  The right stick is mapped too.  Menu (or
  Select+Start) quits.
- Core rebuilt with a 64 MiB texture upload buffer (upstream 512 MiB, clamped
  to half the heap): RSS 536 MB instead of ~1 GB, buffer allocation 1.25 s
  instead of 1.44 s, FPS unchanged at 59.0.  Patch `patches/0001`, build script
  `scripts/build-core.sh`.
- Performance against the earlier GL frontend: in Mario 3D Land (title and
  World 1-1, same `banana-perf performance` profile) the app runs 58.9–59.0 FPS
  to its 59.4, both real-time; it has ~3x the per-frame CPU headroom, somewhat
  less memory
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
- Audio (2026-12-16): follows the earlier GL frontend. The core's audio is resampled
  to 48 kHz into a 170 ms ALSA buffer kept about 80 ms full; the playback rate
  is nudged by +/-1% and a pitch period is inserted below the 52 ms low-water
  mark. A real underrun restarts with silence and a fade. MK7 1x xruns fell
  from 54 in 64.5 s (old ring thread) to 2; 3x/2x had 6 xruns in 45.3 s. The
  low-latency mode halves the ALSA buffer (170 -> 85 ms). `NEROLI_AUDIO_MS` is
  the ALSA buffer in ms (default 170); `NEROLI_AUDIO_FILL` is the 48 kHz target
  queue in frames (default 3840).
- Performance/deployment (2026-12-16/17): MK7's gameplay long frames were a stale
  GPU-written page (a 1-byte poll at `16E55015`).  Patch 0017 clears the written
  bit after a read that has already waited for the decoder; it is default on
  (`NEROLI_READ_CLEAR_WRITTEN=0` restores the old behaviour).  The installed runtime
  core was switched back to the non-LTO `57c8b370` on 2026-12-17 after the LTO
  experiment (the LTO build `4118dcca` and package remain available; the validated
  LTO build `e98dec2c` differs only in its embedded build timestamp); actual-race
  p95 is 16.8–17.1 ms (baseline 26.3 ms).
  LTO gave no p95 gain, but the core shrank 62 -> 53 MiB and RSS 891 -> 882 MiB.  The
  30-minute stress (non-LTO build) was p95 16.94 ms over its last 8 minutes with 62
  audio xruns in 1806.7 s, max CPU/GPU temperature 55.6/55.0 °C and a clean exit.
  The LTO package (`3c838bd0...`) and source archive (`70d6a1ae...`) carry the LTO
  core, the current frontend and the candidate-loading `run.py`; c287, non-LTO
  `57c8b370`, LTO `4118dcca` and the previous frontend (68f91641) are in
  `/data/banana/neroli/userdata/backup/`.  `NEROLI_CORE_CANDIDATE`
  in `run.py` loads a candidate without replacing the installed core, checks it is a
  >=1 MiB ELF and falls back to the installed core on a bad file; tested in the real
  app.  LTO guardrails, Rhythm Heaven/Layton smoke, real-app load and the off-gate
  run passed; a 30-minute LTO stress and PGO are still open.

- Cutscene pace/sync (2026-12-21): the opening of Layton: Azran Legacy ran its
  picture well ahead of the sound. The libretro core skipped presenting a frame
  when the screens had not changed, so `retro_run` would advance several
  emulated VBlanks until the next present; the frontend's page-flip wait only
  paced the presented frames. On a 30 fps cutscene the core therefore ran at
  about 1.7–1.9x real time while the realtime audio stayed at 1x. The libretro
  build now returns true from `RendererBase::ShouldPresentImage` for every
  VBlank (duplicates included), so each `retro_run` is one emulated frame and
  the display paces it. Verified on the first saved Layton scene and the
  opening: the core reports speed ~1.00, 300 VBlanks in 5.0 s, no audio drops
  and no xruns. The frontend audio queue now targets 48 ms (low water 31 ms,
  170 ms ALSA buffer) and ALSA starts at that target instead of one frame,
  which removes the startup xrun at 0 s. Save states from the `rt10-pre.1`
  build based on 249b6c58e are accepted (same archive layout) so existing
  slots still load after the core revision changed.

- Audio clock and save 3 (2026-12-21, after the pacing fix): the libretro build
  had kept the core's realtime audio, so the 60 Hz display path against the 3DS's
  59.831 Hz VBlank made audio fall behind by about 0.2 s a minute; that was the
  remaining long-play drift.  `enable_realtime_audio` is now off for the libretro
  core, producing its 547.005 samples per VBlank; the 60 s and 120 s runs showed
  no growing audio/video error and no xruns.  Save 3's scene at 2x top resolution
  is GPU-bound: the game's 480x800 target becomes 960x1600 (8 passes, ~42 ms a
  VBlank).  At top 1x / bottom 2x the same scene holds 60 Hz with ~15 ms of GPU
  and no xruns.  The quick menu now pauses and closes ALSA and opens a fresh
  queue on resume, so loading a state from the menu does not log underruns
  (verified with slot 3).  The card is left at top 1x, bottom 2x; 2x top is not
  real-time for this scene.

- Motion controls (2026-12-21): the RG DS's ICM-42607-P is at 0x68 on i2c-2, but
  the 7.2.7-banana kernel has no driver for it (the DTS node is still a comment
  and `CONFIG_INV_ICM42600_I2C` is off), and the libretro frontend did not
  provide a sensor interface.  The frontend now configures the chip itself
  (400 Hz, ±2 g, ±2000 dps), polls it at 100 Hz and serves libretro's sensor
  interface; the part is powered down on exit.  The libretro core now converts
  libretro's standard axes to the 3DS HID axes, including the accelerometer's
  gravity sign.  Verified in a Layton run: WHO_AM_I 0x60, first sample 0.986 g
  on Z at rest, core enabled accelerometer and gyroscope at 60 Hz, 0 xruns over
  10 s.  A 100 ms settle after power-up avoids the gyro's reset-data transient
  (the first Yoshi launch read 0x7fff on all gyro axes before the settle; the
  next first sample was 0.984 g on Z and ~0.003 rad/s on the gyro).  A Yoshi
  test then reported left/right reversed; the 3DS HID yaw (screen-up Z axis)
  sign was flipped in the libretro core's axis conversion, and after a still
  unresolved report the roll (out-of-screen Y) sign was flipped as well.  A
  later Yoshi test showed that the horizontal issue was the gravity path:
  enabling `重力左右反转` made the aim correct.  That flip is now on by default,
  and calibration reset no longer clears it.  The standard gyro mapping
  `(-X, +Z, +Y)` was then tried and caused a regression; the empirical
  `(-X, -Z, -Y)` mapping was restored.  The gyro signs still need a gyro-only
  test, for which the new motion test page is available.  No kernel or DTB
  change was needed.
- Motion test page (2026-12-21, same session): Input now has `体感测试 (A)`, a
  live read-only page showing libretro and 3DS accelerometer/gyro X/Y/Z values
  (g and deg/s), the gravity L/R flip, calibration status and the gyro mapping
  `(-X, -Z, -Y)`.  It was then made graphical: two circular joystick-style pads
  show the gravity 3DS X/Z dot and the gyro 3DS Z/X dot, with the numeric rows
  underneath.  Verified through the quick-menu settings path with an automated
  input pass and a captured 640x480 page: the gravity dot was centered and the
  numeric rows showed the expected libretro ~0,0,1 g / 3DS ~0,-1,0 g vector and
  live gyro values.  B returns to the settings list.
- Gravity calibration (2026-12-21, same session): the in-game Input settings now
  have `重力校准 (A)` (five-second countdown, two-second flat sample, stores a
  gravity-to-+Z rotation and 1 g scale in `gravity.cal` beside `neroli.conf`),
  `重力左右反转` (negates accelerometer X) and `重置重力校准 (A)`.  Verified on
  the handheld through the quick-menu settings path: the row started the
  calibration, `GRAVITY: saved ...` appeared, the settings wrote `neroli.conf`,
  and a restart logged `GRAVITY: loaded ...`; our test calibration was removed
  after that check.  The calibration modal uses the physical A button and B
  closes the settings; the quick menu itself still closes with two B presses
  from Quick settings.  The user then calibrated on-device and enabled
  `重力左右反转`, which made Yoshi's aim correct.  The on-device `gravity.cal`
  is kept; the left/right flip is now on by default and the reset row no longer
  clears it.  Yoshi's New Island is left running at slot 1 with that calibration
  active, at the card's current top 2x / bottom 1x settings.
## Core experiments (2026-12)

- RF CPU port on branch `azahar-rf-cpu-port` (2026-12-17/18): patches 0019
  (Dynarmic loop branch, azahar-rf `2ac1ae82`) and 0020
  (`GetInstructionTicksLeft`, azahar-rf `414db592`).  Build and 3000-frame MK7
  runs passed; the A/B against non-LTO `57c8b370` showed no p95 frame-time gain
  (18.71 against 18.66 ms) and a slightly lower main-thread CPU p95 (12.66
  against 12.34 ms), at the edge of noise.  The new core (`244df8cd...`) is now
  the baseline for subsequent A/Bs and is installed on the handheld
  (2026-12-18); the previous non-LTO baseline remains in
  `userdata/backup/neroli_vk.57c8-nolto.so`.  Not promoted to the LTO release
  package; see `docs/performance.md`.  The 414db592 self-switch was already
  present; its memory fast path targets a different MemorySystem layout.
- Before the RF CPU port, the best core was LTO `4118dcca` (LTO default build of
  the current source + patch 0017); MK7 2x/1x actual-race p95 is 16.8–17.1 ms,
  the same as non-LTO `57c8b370` (LTO: 62 -> 53 MiB; RSS 891 -> 882 MiB).  The
  runtime core was switched back to non-LTO `57c8b370` at the user's request on
  2026-12-17; the RF port core replaced it and is now the baseline on
  2026-12-18.  The older
  experiments below are historical; `249b6c5` was the best before 2026-12-16:
  57.4 fps at 1x, 44.7 at 3x.
- Azahar 2127.1: faster GPU (0.73 ms) but slower CPU (code cache removed) and a
  47 ms Mali blit slow path at 3x. azahar-rf: code cache kept, 36.6/44.1, still
  behind the old core at 1x.
- Minimal GPU port (old core + RF `vk_texture_runtime`) fails on the missing
  `vk_image_memory.h`; the texture codec is coupled to the RF's whole renderer
  layer, so it would be a GPU-layer rewrite.  Not pursued.
- RF fixes kept in its tree: teardown skip (`NEROLI_SKIP_VK_TEARDOWN`, default in
  run.py), `WriteOutput` bounds + `output_bank{0}`. See `docs/performance.md`.
- Shelf and save UI (2026-12-21): the in-app picker and the 3DS shelf's extension
  list no longer show `.cia` files; `INSTALL CIA...` still installs the `/cia`
  folder. Save slots show `今天`/`昨天` or `MM-DD HH:MM` (with the year for older
  saves). Loading a save draws a `正在读取` card on both panels and, on success,
  closes the quick menu and resumes the game immediately. Verified with the
  picker dump (`artifacts/shelf-picker.png`), the Load page and both loading-card
  panels (`artifacts/loadtest-quick-bottom-2.png`,
  `artifacts/loadtest-quick-top-99.png`), and a post-load GPU report showing the
  core running with the menu closed. The temporary test slots were removed.
- Upgrade compatibility removed (2026-12-21): the installer no longer copies
  saves/system files from earlier frontends, migrates old
  `/data/banana/azahar` userdata, or removes old azahar tiles/runtime. The
  rollback option and migration markers are gone; `--enable-3ds` remains.

## Open

- The formal MK7 p95 target (16.7 ms) is still not met: the deployed fix gives
  16.8–17.1 ms; the remaining 0.1–0.2 ms is 60 Hz wake jitter rather than a decoder
  wait.  The plan's PGO, full-matrix and a 30-minute LTO stress remain.  See
  `docs/performance.md`.
- The switch is on the card: the image still carries its earlier 3DS frontend
  and settings, so a factory-reset card would go back to it.  Removing them
  needs the BananaOS source/image change (`issues/0003`).
- A 30-minute input run passed; still open: a repeat after reboot (M4) and the
  startup `over33` frames (pipeline cache build).
- The picker's font is ASCII only: CJK file names show as `?`.
- Touch input is not wired from the touchscreen devices (event1/event2) to
  `RETRO_DEVICE_POINTER`; the core's touch options are set but no pointer data
  arrives.
- Texture-loading hitches: the upload buffer is 64 MiB now, but a first-use
  texture or shader still stalls (the startup frame is ~230 ms); pipeline
  warm-up and the texture-decode path need profiling (see `issues/0005`).
- The package carries both the self-built GPL `mali_kbase.ko` and the ARM
  userspace libmali under the Mali EULA (keep the EULA and notices with every
  copy).  The kernel module's source and the libmali hook source are in the
  source package; the runtime-PM-on kernel variant still needs a fix if runtime
  PM is wanted.
- No updater UI and no Store release yet: the catalog entry is a local file
  (`store/catalog-entry.json`).

## Not planned

- Changing the system's default GPU driver permanently.
- Replacing Panfrost for the menu or other emulators.
