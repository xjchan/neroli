# 3DS shelf: switched on the card, not in the image

## Done on the device (2026-12-09)

`neroli_update.py` (run by the package install) now:

- writes `/data/banana/neroli/neroli-3ds`, a launcher that runs the current
  runtime with the game path the menu passes;
- sets `[3ds] run = /data/banana/neroli/neroli-3ds %ROM%` in
  `/data/banana/systems.conf`, leaving every other system and key alone.

`/usr/libexec/banana/systems-merge` then produces
`/run/banana/systems.conf` with the app's `run` line and the image's other
`[3ds]` keys.  A game started through `/data/banana/neroli/neroli-3ds` ran and
exited cleanly (`artifacts/launcher-0.1.0-20261209-193551.log`).

Use `--enable-3ds` to point the shelf at an installed app again.

## Still open (image level)

The image still carries its earlier 3DS frontend and its menu settings.  A
factory-reset card would go back to it.  Removing it needs:

- `system/rootfs/usr/libexec/banana/run-3ds`: drop the earlier-frontend branch
  (or make it call the app when installed);
- delete the old launcher;
- `system/rootfs/etc/banana/systems.conf` + `systems.history`: the `[3ds]`
  comment and the old run value;
- the image packaging scripts: stop installing the old frontend;
- `ui/src/settings*`: remove the old frontend settings.

That is a BananaOS source/image change (and an image build), not something the
card can do.
