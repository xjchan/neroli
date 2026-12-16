# Neroli — a 3DS frontend for BananaOS

Neroli is a standalone 3DS app for BananaOS, next to Peel's GL bridge.  Its
name is the orange blossom: the flower that gives neroli oil, and the flower
Azahar is named for (az-zahr, "blossom"), while the emulator core stays Azahar.
The logo is the blossom; the app icon on the menu's Apps shelf and in the Store
is the 3DS-shaped mark, a clamshell carrying the same blossom.

The app is not a libretro core installed under `/usr/lib/peel`: it is a Store app like EasyCast
or EasyPSP, with its own runtime, driver hand-off and exit path.

The app uses:

- the Azahar libretro core built with Vulkan enabled;
- a native Vulkan + KMS frontend (`neroli`, source `vk_kms.c`) with a two-panel game picker;
- a self-built, kernel-matched `mali_kbase.ko` and EasyCast's `libmali` Vulkan
  ICD while it runs;
- Panfrost for the menu and every other app.

## Status

The app runs: `neroli` shows the game on both panels through the Mali ICD at
93–110 FPS, input and audio work, and the core shuts down cleanly.  For a
Chinese fan translation, put its `shared_font.bin` in
`roms/3ds/fonts/shared_font.bin`: Neroli installs it at launch, no SSH
needed.  A `.cia` in
`/data/roms/3ds` is listed by the picker as an installer: select it and it is
installed into the emulated NAND (updates, DLC and system titles such as a
Chinese shared font).  Encrypted CIAs must be decrypted first.  The
installer writes `/data/banana/neroli` and a tile on the menu's Apps shelf, and
points the 3DS shelf at the app; the same tile can open the app's own picker.
The launcher refuses a Mali module built for another kernel.  The kernel module
is self-built and shipped in the package; the userspace Mali blobs are borrowed
from EasyCast rather than bundled.

See [STATUS.md](STATUS.md), [docs/validation.md](docs/validation.md),
[docs/performance.md](docs/performance.md) (against Peel) and
[docs/package.md](docs/package.md).

## Why a separate app

Peel always starts a core with a GL frontend.  The Vulkan experiments showed
that a native Vulkan + KMS path works, but it needs to take the GPU away from
Panfrost for the duration of the game.  EasyCast already solves that hand-off
for its own emulator:

```text
rmmod panfrost
insmod mali_kbase.ko
VK_ICD_FILENAMES=lib/mali.json
run the Vulkan program
rmmod mali_kbase
modprobe panfrost
```

Neroli applies the same model to the Azahar core.

## Layout

```text
app/runtime/      launcher, installer, compat check, version, assets
app/tiles/        Store tile entry and pictures
docs/             architecture, validation, packaging
issues/           open findings
store/            Store catalog entry and its media
patches/          core changes needed for libmali
scripts/          build, package, device and verification helpers
dist/             release packages (built)
artifacts/        validation logs and frame dumps copied from the device
build/            vk_kms and the test programs
output/           toolchain, core source/build products, EasyCast blobs
```

## Settings

The settings screen and the game picker are in **Chinese**.  After changing
their strings, regenerate the glyph table with
`python3 scripts/make-ui-font.py` (Pixelify Sans for Latin and Fusion Pixel
12px for Chinese, only the used characters; both are SIL OFL 1.1).

**Select+Start** in a game opens the app's settings screen (it pauses the game
and draws on both panels); the picker's **Start** opens it before a game.
UP/DOWN choose, LEFT/RIGHT change, B saves to
`userdata/config/neroli.conf` and closes.  The options are the core's
resolution, texture filter, model, region, language, CPU clock/JIT, shader
cache, audio emulation and analog settings, plus the app's screen swap and
stretch.  See [docs/settings.md](docs/settings.md).

## Controls

The app runs until you quit: the **Menu button** (or Select+Start) ends the
game and hands the GPU back to Panfrost; the menu comes back.  The picker uses
UP/DOWN to choose, A to start, B or Menu to leave.  The left stick is the 3DS
circle pad (its ±1800 evdev range is scaled to ±32767) and the right stick is
the C-stick.  The old test harness's `VKTEST_FRAMES` still limits a run when
set, but the launcher never sets it.

## 3DS shelf

The installer points the 3DS shelf at the app: `/data/banana/systems.conf` gets
`[3ds] run = /data/banana/neroli/neroli-3ds %ROM%`, a small launcher that runs
`runtime/$(current)/run.py $ROM`.  Peel is no longer used; its files stay on
the image.  To go back:

```sh
python3 /data/banana/neroli/runtime/0.1.0/neroli_update.py --revert-3ds
```

The menu reads the systems list at startup, so restart it after a switch.

## Build

```sh
sh scripts/build-native.sh          # vk_kms + the test programs
sh scripts/build-core.sh            # LTO neroli_vk.so (about 16 min; local hostroot cmake)
LTO=0 sh scripts/build-core.sh      # non-LTO core in build/core
sh scripts/make-package.sh          # dist/neroli-<version>-bananaos-aarch64.tar.gz
sh scripts/test-compat.py           # compat.py unit tests
```

Device helpers (handheld at `root@192.168.1.121` by default):

```sh
sh scripts/verify-driver.sh                 # the 10-frame driver test
sh scripts/probe-teardown.sh                # teardown probe
sh scripts/run-kms.sh                       # vk_kms on both panels
sh scripts/install-dev.sh                   # install the package
sh scripts/test-launcher.sh                 # launcher with a game
sh scripts/test-tile.sh [--down]            # the tile, picker, game
```

To test a candidate core without replacing the installed one, point
`NEROLI_CORE_CANDIDATE` at it; `run.py` checks it is a >=1 MiB ELF and falls back
to the installed `neroli_vk.so` if it is missing or damaged.  The normal tile launch
never sets this variable.  Patch 0017 (the stale GPU-written-page fix) is now
default in the installed core; `NEROLI_READ_CLEAR_WRITTEN=0` turns it off for
comparison:

```sh
NEROLI_CORE_CANDIDATE=/data/banana/neroli/userdata/candidate/neroli_vk.so \
GAME="/data/roms/3ds/Mario Kart 7-decrypted.cci" sh scripts/test-launcher.sh
```

## Licenses

The core is GPL-3.0-or-later; the package also contains MIT, BSD, Apache,
LGPL, zlib, OFL and other components.  The component list and required
notices are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); the full
license texts are in [LICENSES/](LICENSES/).  `scripts/make-package.sh` puts
both into the package (`runtime/<version>/licenses/`), and the corresponding
source is packaged by:

```sh
sh scripts/make-source-package.sh   # dist/neroli-<version>-source.tar.gz
```

The app's own frontend/launcher code has no license file yet; choose one before
redistributing it (a GPL-compatible license is recommended because the core is
GPL-3.0-or-later).  The self-built `mali_kbase` kernel module is GPL-2.0; the
ARM userspace libmali is proprietary and is not redistributed by default;
`--with-driver` packages it under ARM's EULA.  See
[docs/mali-kbase.md](docs/mali-kbase.md).


