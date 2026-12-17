# Neroli

<p align="center"><img src="assets/icon-512.png" width="160" alt="Neroli orange blossom"></p>

[English](README.md) | [简体中文](README.zh-CN.md)

**Neroli is a Nintendo 3DS frontend for BananaOS.** It runs the **Azahar**
libretro core with its Vulkan renderer on the Mali GPU and presents both 3DS
screens through a native Vulkan + KMS frontend. For the duration of a game it
takes the GPU away from Panfrost — unloading Panfrost, loading a
kernel-matched `mali_kbase.ko`, and using the bundled Mali userspace Vulkan
driver — and restores Panfrost and the clocks on exit, even after a failure.

Neroli is a Store app, not a libretro core under `/usr/lib/peel`: its launcher,
driver hand-off, installer, game picker, quick menu, settings and exit path are
its own. The name is the orange blossom — the flower behind neroli oil and the
flower Azahar is named for (az-zahr, "blossom"); the emulator core stays Azahar.

## Features

- **Both screens, one GPU path.** `neroli` presents the core's 400×480 frame on
  both RG DS panels: the top screen letterboxed into 640×384 on DSI-2, the
  bottom screen at 640×480 on DSI-1. The presenter imports DRM dumb buffers as
  Vulkan images and blits on the GPU, with three scanout buffers per panel so
  the previous frame's flip stays off the render path. There is no CPU copy;
  the default path adds one frame of display latency.
- **Vulkan on Mali.** Azahar's Vulkan renderer runs on the Mali-G52 through
  the bundled Mali userspace driver (libmali 29.1.0) and Neroli's own
  `mali_kbase.ko`, built from the Rocknix source with runtime PM disabled. The
  build disables the two extensions whose libretro entry points are null on
  this loader, and the core's GPU command decoder thread is on by default.
- **Safe GPU hand-off.** `run.py` checks aarch64 and the module's vermagic
  before unloading anything, so a BananaOS kernel change produces a clear
  refusal instead of a black screen. It applies the performance profile (CPU
  governor, GPU up to 800 MHz) and, in a `finally` path, unloads `mali_kbase`,
  restores Panfrost and the clock limits. A frontend crash exits through the
  same cleanup.
- **BananaDS-style quick menu.** The function key (Menu/F) or Select+Start
  pauses the game and opens a menu on both panels: Resume, Save, Load, Quick
  settings, Restart, Quit and a brightness row. It reads the pad and the bottom
  touchscreen itself; save/load has eight slots with a 256×384 picture and date,
  and overwrite, restart and quit ask first. R stays the game's R button.
- **Per-game save states.** Each game has eight slots under
  `userdata/states/<rom-name>-<hash>/`. A 306 MB state saves in about 2.5 s and
  loads in about 3.8 s (zstd, four workers); the old shared slots move into the
  first game's folder.
- **Settings that reach the core.** The in-app screen edits the core's libretro
  variables and the frontend's options: independent top/bottom resolution
  (bottom defaults to 1×), texture filter, 3DS model, region, system language,
  CPU clock/JIT, shader cache, audio emulation, right-stick mode, deadzone,
  touch cursor, panel swap, stretch, FPS overlay and low-latency mode. Values go
  to `userdata/config/neroli.conf` and the core re-reads them; JIT and model
  changes need a restart. UI strings follow BananaOS's system language (`zh-*` →
  Chinese, otherwise English; `NEROLI_LANG` overrides).
- **Controls, touch and audio.** The D-pad, both sticks, buttons and Start/Select
  are read straight from evdev; stick ranges are scaled to the core's ±32767.
  The bottom touchscreen drives `RETRO_DEVICE_POINTER` and the core's crosshair,
  and the quick menu and settings respond to taps. Audio is resampled to 48 kHz
  into an ALSA queue (170 ms by default, 85 ms in low-latency mode) with drift
  correction and xrun recovery.
- **Native shelf integration.** The installer writes the runtime, the Apps-shelf
  tile, the 3DS shelf `run` line and `[3ds]` extensions, and migrates Peel's
  saves/system files once. The 3DS shelf launches a game directly; the Apps tile
  with no game starts the only game or opens the picker. Launches also extract
  SMDH icons and write `gamelist.xml` for the shelf.
- **CIA installs and shared fonts.** The picker installs `.cia` files into the
  emulated NAND; `INSTALL CIA...` installs every `.cia` in
  `/data/roms/3ds/cia`. A user-supplied `shared_font.bin` in `roms/3ds/fonts/`
  is installed at launch and preferred by the core, so Chinese/Korean fan
  translations render without SSH. Encrypted CIAs are refused.

## Requirements

- An Anbernic RG DS with its two 640×480 DSI panels, running aarch64 BananaOS
  with kernel `7.2.7-banana` (validated on BananaOS 0.7.0). The packaged Mali
  module is built for that kernel; after a BananaOS kernel change the launcher
  refuses to start until a matching module is built.
- No separate driver installation: the package carries the Mali kernel module
  and the userspace `libmali`. The userspace driver is ARM's proprietary
  driver, redistributed under the Mali EULA; the licence and notices are in the
  package.
- 3DS dumps in `/data/roms/3ds` (`.3ds`, `.cci`, `.cxi`) and `.cia` installers
  in `/data/roms/3ds/cia`. Encrypted CIAs must be decrypted first.

## Install

The package is a Store payload with no top folder, and its own installer
(`neroli_update.py --setup`) does the work. The Store entry in `store/` points
at that installer, so the Store and a hand install run the same code. The
installer:

- copies `runtime/<version>` into `/data/banana/neroli`, updates `current` and
  keeps the old version in `previous`;
- creates `userdata/{save,system,config,home,data,logs}` without touching
  existing files;
- writes the Apps-shelf tile (`/data/store/tiles/Neroli.sh`, its `gamelist.xml`
  line and pictures) and the 3DS shelf switch (`[3ds] run = ...` and `ext`);
- copies Peel's saves/system files once, without overwriting, with a
  `.peel-migrated` marker.

Build and install from a checkout:

```sh
sh scripts/make-package.sh
sh scripts/install-dev.sh
```

`install-dev.sh` copies the package to the handheld over SSH and runs the
installer. The handheld defaults to `root@192.168.1.121`; set `DEVICE=...` or
`KEY=...` to change it. For a local Store test and the catalog entry, see
[store/README.md](store/README.md) and [docs/package.md](docs/package.md).

The 3DS shelf launcher is `/data/banana/neroli/neroli-3ds`. The installer points
`/data/banana/systems.conf` at it and lets the shelf list native dumps (`.3ds`,
`.cci`, `.cxi`, `.cia`) next to Pocket Native `.sh` launchers, which are handed
back to the image's `run-3ds`. The menu reads the systems list at startup, so
restart it after a switch. To go back to Peel:

```sh
python3 "/data/banana/neroli/runtime/$(cat /data/banana/neroli/current)/neroli_update.py" --revert-3ds
```

## Usage

### Launching and the picker

A game chosen on the 3DS shelf is passed straight to Neroli. The Apps tile has
no game argument: the launcher starts the card's only game if it finds exactly
one, otherwise the picker opens.

The picker lists `.3ds`, `.cci`, `.cxi` and `.cia` files in `/data/roms/3ds`.
Its first row, `INSTALL CIA...`, installs every `.cia` in
`/data/roms/3ds/cia`; a `.cia` picked from the list is installed instead of
launched. UP/DOWN choose, A starts or installs, START opens the settings screen,
and B or the function key returns to the menu.

### In-game quick menu

The function key (Menu/F) or Select+Start pauses the game and opens the quick
menu on both panels: Resume, Save, Load, Quick settings, Restart, Quit and a
brightness row. The D-pad moves, A chooses, B or Start goes back, and the
function key closes it. Save and Load have eight slots in a 2×4 grid, each with
a 256×384 picture and date; saving over a used slot, restarting and quitting ask
first. Quick settings holds volume (ALSA `Master`), brightness (the panels'
backlights) and Game settings.

### Settings

The settings screen opens from the picker with START, or in a game through
Quick menu → Quick settings → Game settings. UP/DOWN choose a row, LEFT/RIGHT or
A changes the value, and B saves and closes. It also takes bottom-panel touches.
The file is `userdata/config/neroli.conf` (`key = value` per line); the core is
told to re-read its variables, so most options apply on the next frame.

The list covers top and bottom resolution independently, texture filter, 3DS
model, region, system language, CPU clock, CPU JIT, shader cache, audio
emulation, right-stick mode, deadzone, touch cursor, panel swap, stretch, FPS
overlay and low-latency mode. The `Language` row is the *emulated 3DS* language;
the app's own strings follow BananaOS's system language instead.

The UI strings live in `vk_kms.c` and their glyph table in `ui_font.h`. After
changing strings, regenerate the table with:

```sh
python3 scripts/make-ui-font.py
```

It uses Pixelify Sans for Latin and Fusion Pixel 12px for Chinese, includes only
the characters the strings use, and both fonts are SIL OFL 1.1.

### Controls

| Input | Function |
|---|---|
| D-pad | 3DS D-pad |
| Left stick | 3DS Circle Pad (evdev range scaled to ±32767) |
| Right stick | C-stick, or the touch pointer per the right-stick setting |
| A/B/X/Y, L/R, Start/Select | the 3DS buttons |
| Bottom touchscreen | 3DS touchscreen pointer; quick menu and settings accept taps |
| Function key (Menu/F) or Select+Start | open the quick menu in a game |

In the picker, UP/DOWN choose, A starts, START opens settings and B returns. The
bottom touchscreen is the Goodix device at `fe5e0000.i2c` by default;
`NEROLI_TOUCH` / `VK_KMS_TOUCH` select another node.

The default display path presents one frame behind the core (about 16.7 ms).
Low-latency mode waits for the current frame's blit and flips it immediately,
and halves the ALSA buffer to 85 ms, at the cost of a repeated frame when a
vblank is missed. `NEROLI_AUDIO_MS` and `NEROLI_AUDIO_FILL` override the audio
buffer and target queue; see [docs/settings.md](docs/settings.md).

### CIA installers and shared fonts

Put CIA files in `/data/roms/3ds/cia` and choose `INSTALL CIA...` in the picker
to install them all, or select a `.cia` listed in the picker. A `.cia` argument
given to `run.py` is installed and exits without starting a game. Installation
goes into the emulated NAND and covers updates, DLC and system titles. Encrypted
CIAs are refused and must be decrypted first.

Azahar's built-in shared font is Latin/Japanese only. Some Chinese and Korean
fan translations need the console's font: put the font tool's `shared_font.bin`
in `roms/3ds/fonts/shared_font.bin` (or `roms/3ds/shared_font.bin`) and start
Neroli once. `run.py` validates it and installs it to
`userdata/system/shared_font.bin` and the core's sysdata; the core prefers it
over the built-in font. It can also be placed directly at
`userdata/system/shared_font.bin`.

### Save data and logs

Everything user-visible lives under `/data/banana/neroli/userdata`:

- `save/` — the core's save directory (`NEROLI_SAVE`);
- `system/` — system files, including an installed shared font (`NEROLI_SYSTEM`);
- `config/neroli.conf` — settings;
- `states/<rom-name>-<hash>/` — per-game save-state folders (`slotN.state`,
  `slotN.pic`);
- `home/`, `data/` — the core's XDG directories;
- `logs/` — `run-*.log` and `frontend-*.log`.

Updates keep `userdata`. The launcher keeps the last 10 run logs and 5 frontend
logs. Peel's `save/` and `system/` files are copied in once by the installer,
without overwriting files Neroli already has.

## How it works

```text
run.py
  ├─ check aarch64 and the Mali module's vermagic
  ├─ rmmod panfrost → insmod mali_kbase.ko → /dev/mali0
  ├─ apply the performance profile (CPU governor, GPU 800 MHz)
  ├─ start neroli (Vulkan + KMS frontend) → Azahar core (Vulkan on libmali)
  └─ finally: rmmod mali_kbase → restore Panfrost and the clocks
```

- `neroli` takes DRM master before the Vulkan device exists: libmali claims it
  at device creation, so a later request would fail.
- The Mali ICD can import a dma-buf but not export one. The frontend registers
  DRM dumb buffers as `ABGR8888` and imports them with
  `VK_EXT_external_memory_dma_buf`, then blits the core's frame into them on
  the GPU. Three buffers per panel are flipped one frame later.
- The Vulkan queue is shared with the core's GPU worker thread; the frontend's
  `lock_queue`/`unlock_queue` callbacks are a real mutex.
- The ARM build disables `VK_KHR_timeline_semaphore` and
  `VK_EXT_external_memory_host` for this libretro loader, and the core's GPU
  decoder thread (`NEROLI_GPU_DECODER=1`) is on by default. Patch 0017, which
  clears a stale GPU-written page, is also default; `NEROLI_READ_CLEAR_WRITTEN=0`
  restores the old behaviour.
- Kernel mismatch touches no module. A failed load restores Panfrost; a
  frontend crash exits through its `SIGSEGV` handler and the launcher's cleanup.

See [docs/architecture.md](docs/architecture.md),
[docs/validation.md](docs/validation.md), [docs/performance.md](docs/performance.md)
and [patches/README.md](patches/README.md) for the details and measurements.

## Build

The release binaries are not committed. A full build uses the vendored aarch64
toolchain, libretro headers and host tools under `output/vulkan-feasibility/`
and the Azahar core fork in the `third_party/azahar` submodule; the Mali kernel
module build needs the Linux and Rocknix `mali_kbase` source trees under
`.work/mali-kbase/`; the bundled userspace driver comes from
`output/vendor-gpu/mali/lib/`. Those large inputs are not tracked by Git; see
[WORKSPACE.md](WORKSPACE.md) and [docs/mali-kbase.md](docs/mali-kbase.md).
Initialize the core submodule first with
`git submodule update --init --recursive`.

```sh
sh scripts/build-native.sh          # build/vk_kms and the test programs
sh scripts/build-mali-kbase.sh      # self-built mali_kbase.ko (7.2.7-banana)
sh scripts/build-core.sh            # LTO Azahar core (about 16 min)
LTO=0 sh scripts/build-core.sh      # non-LTO core in build/core
sh scripts/make-package.sh          # dist/neroli-<version>-bananaos-aarch64.tar.gz
sh scripts/make-source-package.sh   # dist/neroli-<version>-source.tar.gz
```

`make-package.sh` needs the runtime-PM-off module from `artifacts/mali-kbase/`
(or `MALI_KBASE=...`) and the userspace driver from `output/vendor-gpu/mali/lib/`
(or `MALI_LIB=...`). Both are bundled in the package; ARM's Mali EULA applies
to the userspace driver.

Tests that need no device:

```sh
python3 scripts/test-compat.py
python3 scripts/test-3ds-conf.py
python3 scripts/test-package.py
```

Device helpers (the handheld defaults to `root@192.168.1.121`):

```sh
sh scripts/verify-driver.sh                 # 10-frame driver smoke test
sh scripts/probe-teardown.sh                # teardown probe
sh scripts/run-kms.sh                       # frontend on both panels
sh scripts/install-dev.sh                   # install the package
sh scripts/test-launcher.sh                 # launcher with a game
sh scripts/test-tile.sh [--down]            # tile, picker, game
sh scripts/bench-mk7-2x.sh                  # repeatable MK7 frame-time runs
```

To try a candidate core without replacing the installed one, point
`NEROLI_CORE_CANDIDATE` at it; `run.py` checks for a >= 1 MiB ELF and falls back
to the installed `neroli_vk.so` if it is missing or damaged:

```sh
NEROLI_CORE_CANDIDATE=/data/banana/neroli/userdata/candidate/neroli_vk.so \
GAME="/data/roms/3ds/Mario Kart 7-decrypted.cci" sh scripts/test-launcher.sh
```

After a BananaOS reinstall, see [docs/reinstall.md](docs/reinstall.md) and
`scripts/reinstall-after-bananaos.sh`.

## Current state and limits

As of 2026-12-17 the app is installed and running on BananaOS 0.7.0, kernel
`7.2.7-banana`, on an Anbernic RG DS:

- Both panels, input, audio, touch, the quick menu, save states, settings, the
  picker, CIA installs and shared fonts work; the frontend and core exit cleanly
  and restore Panfrost.
- The package carries both Mali drivers: a 10-frame run after installing it
  loaded `mali_kbase.ko` and `libmali` from `runtime/0.1.0/` (VK_DRIVER: Mali-G52
  29.1.0), exited 0 and restored Panfrost; no EasyCast installation is needed.
- In Mario Kart 7 at 2x/1x the real app measured p50 16.7 ms and p95
  16.8–17.1 ms; a 30-minute stress run held p95 16.94 ms and exited cleanly.
  The formal 16.7 ms p95 target and the LTO stress/PGO runs are still open.
- The first frame takes about 230 ms for pipeline creation, and first use of a
  texture or shader still stalls ([issues/0005](issues/0005-texture-hitches.md)).
- There is no public Store release or updater UI yet; the catalog entry is local
  ([issues/0004](issues/0004-store-release.md)).
- The Mali userspace driver is now bundled in the package under the Mali EULA;
  the launcher and installer no longer look for EasyCast in the app runtime.
- The BananaOS image still carries Peel, so a factory-reset card goes back to
  Peel ([issues/0003](issues/0003-3ds-shelf-hook.md)).

The full history and per-test results are in [STATUS.md](STATUS.md); the
milestones are in [ROADMAP.md](ROADMAP.md).

## Documentation

- [STATUS.md](STATUS.md) — current state, open items and history.
- [ROADMAP.md](ROADMAP.md) — milestones.
- [WORKSPACE.md](WORKSPACE.md) — workspace layout and build inputs.
- [docs/architecture.md](docs/architecture.md) — launch sequence, display,
  failure behaviour.
- [docs/validation.md](docs/validation.md) — driver, display, input and audio
  validation.
- [docs/performance.md](docs/performance.md) — benchmarks against Peel and core
  experiments.
- [docs/settings.md](docs/settings.md) — every setting and environment variable.
- [docs/package.md](docs/package.md) — packaging, installer, Store entry, driver
  licensing.
- [docs/mali-kbase.md](docs/mali-kbase.md) — self-built Mali kernel module.
- [docs/bottom-screen-1x.md](docs/bottom-screen-1x.md),
  [docs/pica-threading.md](docs/pica-threading.md),
  [docs/reinstall.md](docs/reinstall.md) — the bottom-screen resolution work, the
  renderer threading notes and reinstall recovery.
- [patches/README.md](patches/README.md) — core patches.
- [store/README.md](store/README.md) — Store catalog entry and local Store test.
- [third_party/mali-hook/README.md](third_party/mali-hook/README.md) — source
  and provenance of the bundled Rockchip libmali hook.

## Licenses

The Azahar core is GPL-3.0-or-later; the package also contains MIT, BSD, Apache,
LGPL, zlib, OFL and other components. The component list and required notices
are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); the full texts are in
[LICENSES/](LICENSES/). `scripts/make-package.sh` puts both into the package
(`runtime/<version>/licenses/`), and the corresponding source is packaged by
`scripts/make-source-package.sh`.

The app's own frontend and launcher code has no license file yet; choose one
before redistributing it (a GPL-compatible license is recommended because the
core is GPL-3.0-or-later). The self-built `mali_kbase` kernel module is
GPL-2.0. The ARM userspace libmali is proprietary and is bundled under the Mali
EULA; the GPL source for the bundled libmali hook is in
[third_party/mali-hook/](third_party/mali-hook/) and in the source archive. Keep
the EULA and notices with every copy. See [docs/mali-kbase.md](docs/mali-kbase.md).
