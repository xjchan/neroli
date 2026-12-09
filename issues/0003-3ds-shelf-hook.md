# 3DS shelf: switched on the card, not in the image

## Done on the device (2026-12-09)

`azahar_update.py` (run by the package install) now:

- writes `/data/banana/azahar/azahar-3ds`, a launcher that runs the current
  runtime with the game path the menu passes;
- sets `[3ds] run = /data/banana/azahar/azahar-3ds %ROM%` in
  `/data/banana/systems.conf`, leaving every other system and key alone;
- copies Peel's saves/system files (no-clobber, once) into
  `userdata/{save,system}` before the switch.

`/usr/libexec/banana/systems-merge` then produces
`/run/banana/systems.conf` with the app's `run` line and the image's other
`[3ds]` keys.  A game started through `/data/banana/azahar/azahar-3ds` ran and
exited cleanly (`artifacts/launcher-0.1.0-20261209-193551.log`).

Revert: `python3 .../azahar_update.py --revert-3ds` (sets `run` back to
`/usr/libexec/banana/run-3ds %ROM%`); the image's `run-3ds` then uses Peel
again.  `--enable-3ds` switches back.

## Still open (image level)

The image still carries Peel: `/usr/lib/peel` (the GL core and frontend),
`/usr/libexec/banana/run-peel`, `run-3ds`'s Peel branch, and the Peel settings
in the menu (`peel_resolution`, `peel_upscaling`, `peel_framegen`,
`peel_language`).  A factory-reset card goes back to Peel.  Removing them:

- `system/rootfs/usr/libexec/banana/run-3ds`: drop the run-peel branch (or make
  it call the app when installed);
- delete `system/rootfs/usr/libexec/banana/run-peel`;
- `system/rootfs/etc/banana/systems.conf` + `systems.history`: the `[3ds]`
  comment and the old run value;
- `tools/peeledos/package-rgds.sh` / `package-rgds-plus.sh`: stop installing
  `/usr/lib/peel`;
- `ui/src/settings*`: remove the Peel settings.

That is a BananaOS source/image change (and an image build), not something the
card can do.
