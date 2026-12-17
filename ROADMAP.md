# Roadmap

## M0 — driver validation

- [x] Extract EasyCast's `mali_kbase.ko` and libmali Vulkan ICD.
- [x] `rmmod panfrost`, `insmod mali_kbase.ko`, `/dev/mali0` appears.
- [x] Create a Vulkan device on Mali-G52.
- [x] Render 10 frames of Mario 3D Land through the Azahar core.

## M1 — native KMS on Mali

- [x] Run `vk_kms` with the Mali ICD and see both panels.
- [x] Confirm input, audio and output format (uinput gamepad, ALSA 32728 Hz
      stereo, frames dumped from the scanout buffers).
- [x] Measure frame time and hitches with the vendor driver: 93–110 FPS,
      GPU 2–4 ms, first frames up to 250 ms (shader/pipeline cache).
- [x] Take DRM master before the core creates its Vulkan device (libmali takes
      it at device creation).

## M2 — clean app lifecycle

- [x] The teardown hang does not reproduce with the current core: every run
      ends with `Shutdown OK` and exit 0.
- [x] Restore Panfrost and the menu reliably, including on failure
      (`run.py` restores in a `finally` block; the kernel-mismatch path touches
      no module).
- [x] Add a log file under `/data/banana/neroli/userdata/logs` (launcher log and
      frontend log) and prune old ones.
- [x] Restore the GPU governor when the app exits.

## M3 — Store package

- [x] Runtime layout, `current` version pointer (`previous` kept).
- [x] `compat.py` vermagic check against `mali_kbase.ko` (unit-tested; refuses a
      module built for another kernel).
- [x] Tile, catalog entry and install path (`neroli_update.py --setup`,
      `/data/store/tiles/neroli`).
- [x] Refuse to start on a kernel/driver mismatch instead of black-screening.
- [x] Point the 3DS shelf at the app on the device (`/data/banana/systems.conf`
      + `neroli-3ds` launcher, written by the installer; reversible).
- [x] Bundle the Mali userspace driver under the Mali EULA so the package no
      longer needs an installed EasyCast (hook source included).
- [ ] Remove Peel from the BananaOS image (`run-peel`, `/usr/lib/peel`, the Peel
      settings), so a fresh card starts the app too.
- [ ] Make the Store entry a real release.

## M4 — stability

- [ ] 30 minutes in a level with input.
- [ ] Verify Panfrost returns after exit and after a crash (exit path done;
      crash path: the frontend's `SIGSEGV` handler exits, the launcher restores).
- [ ] Document the Mali EULA and what may be redistributed.

## M5 — polish

- [ ] CJK font in the picker, game art, last-played shortcut.
- [ ] Save migration from Peel's directory.
- [ ] On-screen error UI for launcher failures (today: the log only).
