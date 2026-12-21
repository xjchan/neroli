# Neroli

<p align="center"><img src="assets/icon-512.png" width="160" alt="Neroli orange blossom"></p>

[English](README.md) | [简体中文](README.zh-CN.md)

## Introduction

**Neroli is a native Nintendo 3DS frontend for BananaOS on the Anbernic RG DS.**
It runs the Azahar libretro core with its Vulkan renderer on the Mali-G52 and
presents both 3DS screens through its own Vulkan + KMS frontend.

It is a self-contained app: the launcher, GPU hand-off, installer, game picker,
quick menu, per-game save states and settings are part of this project, not a
generic RetroArch setup. During a game it takes the GPU from Panfrost, loads a
kernel-matched `mali_kbase.ko` and the bundled Mali userspace driver, and
always restores Panfrost and the clocks on exit, even after a failure.

The name comes from the orange blossom, the flower behind neroli oil and the
flower Azahar is named for; the emulator core remains Azahar.

## Tech stack

| Layer | Technology |
| --- | --- |
| Platform | Anbernic RG DS, BananaOS, aarch64 Linux, kernel `7.2.7-banana` |
| Emulation | Azahar libretro core (Citra fork), C++, Vulkan renderer |
| Frontend | C, libretro API, Vulkan, DRM/KMS, libdrm, evdev, ALSA |
| GPU | Mali-G52; ARM libmali 29.1.0; self-built Rocknix `mali_kbase.ko`; Panfrost hand-off |
| Input | evdev gamepad, bottom touchscreen, ICM-42607-P IMU over I²C |
| Runtime | Python 3 launcher and installer, shell scripts |
| Build | aarch64 GCC cross-toolchain; CMake/Ninja for the core |
| UI | 1-bit bitmap interface, Pixelify Sans and Fusion Pixel 12px |

## Features

- **Dual-screen Vulkan output.** Both 640×480 panels show the 3DS screens
  through the Mali Vulkan driver. The presenter imports DRM dumb buffers as
  Vulkan images, keeps three scanout buffers per panel and does no CPU copy.
- **Safe GPU hand-off.** The launcher checks the kernel and module before
  touching anything, applies the performance profile, and always restores
  Panfrost, the clocks and the menu on exit or after a crash.
- **BananaDS-style quick menu and save states.** Resume, Save, Load, Quick
  settings, Restart and Quit; eight per-game slots with 256×384 screenshots and
  relative times, overwrite/restart/quit confirmations, a loading card during
  reads, and automatic return to the game after a successful load.
- **Settings that reach the core.** Independent top/bottom resolution, texture
  filter, 3DS model, region, language, CPU clock and JIT, shader cache, audio
  emulation, input, touch, panel layout, FPS overlay and low-latency mode.
  Values are stored in `userdata/config/neroli.conf` and applied to the core.
- **Input, touch and motion.** The D-pad, both sticks and all buttons are read
  from evdev; the bottom touchscreen drives the 3DS touch pointer. The
  ICM-42607-P gyroscope and accelerometer are read directly and include gravity
  calibration, left/right flip and a graphical live test page.
- **Sync-safe audio.** Sound is generated on the emulated video clock and
  resampled into a 48 kHz ALSA queue with drift correction and xrun recovery,
  so long sessions do not build up audio lag.
- **Shelf integration and installers.** The picker, BananaOS 3DS shelf, SMDH
  icons, `gamelist.xml`, per-game save folders, `.cia` installation from
  `/data/roms/3ds/cia` and optional shared fonts for Chinese/Korean translations
  are built in. `.cia` files are not listed as games on the shelf.

## Getting started

**Requirements:** an Anbernic RG DS (Mali-G52, two 640×480 DSI panels) running
BananaOS on aarch64 with kernel `7.2.7-banana`; 3DS dumps in `/data/roms/3ds`
and CIA installers in `/data/roms/3ds/cia`. No separate driver installation is
needed: the package carries the Mali kernel module and userspace driver.

The release binaries are not committed. From a checkout:

```sh
git submodule update --init --recursive
sh scripts/build-native.sh
sh scripts/build-mali-kbase.sh
sh scripts/build-core.sh
sh scripts/make-package.sh
sh scripts/install-dev.sh
```

The large local build inputs and the Store packaging flow are described in
[WORKSPACE.md](WORKSPACE.md), [docs/package.md](docs/package.md) and
[docs/mali-kbase.md](docs/mali-kbase.md).

## Credits

Neroli is built on the work of many projects, and its interface owes a great
deal to the dual-screen handheld frontends that came before it. Thanks to:

- [Azahar](https://github.com/azahar-emu/azahar) and
  [Citra](https://github.com/citra-emu/citra) for the 3DS emulator core and
  Vulkan renderer.
- [libretro](https://github.com/libretro) and RetroArch for the libretro API and
  conventions.
- **BananaOS**, **BananaDS**, **SuperDrastic** and **ROCKNIXDS Pixel** for the
  host platform and for the menu, picker layout and palette inspiration.
  BananaDS's fonts and menu are the reference for Neroli's own UI.
- [ROCKNIX](https://github.com/ROCKNIX/distribution) and
  [EasyCast](https://github.com/artmanul7/easycast) for the Rocknix
  `mali_kbase` source and the validated libmali package; ARM and Rockchip for
  the Mali userspace driver and libmali hook.
- The [Pixelify Sans](https://github.com/eifetx/Pixelify-Sans) and
  [Fusion Pixel](https://github.com/TakWolf/fusion-pixel-font) authors for the
  UI fonts.

The full component and license list is in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Documentation

- [docs/architecture.md](docs/architecture.md) — launch sequence, display, input,
  audio and failure behaviour.
- [docs/settings.md](docs/settings.md) — every setting and environment variable.
- [docs/package.md](docs/package.md) — build, installer, Store entry and driver
  licensing.
- [docs/validation.md](docs/validation.md) — driver, display, input and audio
  validation.
- [docs/performance.md](docs/performance.md) — benchmarks and core experiments.
- [docs/mali-kbase.md](docs/mali-kbase.md) — self-built Mali kernel module.
- [docs/reinstall.md](docs/reinstall.md) — recovery after a BananaOS reinstall.
- [STATUS.md](STATUS.md) and [ROADMAP.md](ROADMAP.md) — current state and
  milestones.

## Licenses

The Azahar core is GPL-3.0-or-later; the package also contains MIT, BSD, Apache,
LGPL, zlib, OFL and other components. The component list and required notices
are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md); the full texts are in
[LICENSES/](LICENSES/).

The app's own frontend and launcher code has no license file yet; choose one
before redistributing it (a GPL-compatible license is recommended because the
core is GPL-3.0-or-later). The self-built `mali_kbase` kernel module is
GPL-2.0. The ARM userspace libmali is proprietary and is bundled under the Mali
EULA; the GPL source for the bundled libmali hook is in
[third_party/mali-hook/](third_party/mali-hook/) and in the source archive. Keep
the EULA and notices with every copy. Corresponding source is produced by
`scripts/make-source-package.sh`.
