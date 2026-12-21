# After a BananaOS reinstall

A BananaOS reinstall replaces the root slots and, depending on how the card is
written, `/data` too: the app, its saves, its settings and the 3DS shelf switch
can be gone.  The Neroli package is self-contained, so the Mali kernel module
and the userspace `libmali` it needs come back with the package; no separate
EasyCast installation is required.

The app itself is on the PC (`dist/neroli-<version>-bananaos-aarch64.tar.gz`) and
the saves were backed up before the reinstall:

- `artifacts/backup-20261209/neroli-userdata.tar.gz`
  (`userdata/{config,save,system}`, the 101 files of the saves and JIT caches);
- `artifacts/backup-20261209/{systems.conf,version.txt}`.

## Reinstall

1. Boot BananaOS, connect it to Wi-Fi, and make sure SSH works from the PC
   (`ssh root@<device>`; BananaOS keeps the key in `/data/banana/ssh`, so a card
   wipe needs the key authorised again).  Note the IP if it changed.
2. Run:

   ```sh
   DEVICE=root@192.168.1.121 scripts/reinstall-after-bananaos.sh \
       --restore artifacts/backup-20261209
   ```

   The script waits for the device, checks the package's self-built
   `mali_kbase.ko` against the new kernel, builds the package (with the bundled
   userspace driver), installs it (`/data/banana/neroli`, the tile and the 3DS
   shelf switch), and restores the backed-up saves and settings.
3. With `--test` it also starts a game through the 3DS shelf's launcher and
   checks the exit path (needs a game in `roms/3ds`; `GAME=` names it).

## If the kernel changed

The app refuses a Mali module built for another kernel (that is the vermagic
check).  The packaged module is for `7.2.7-banana`; a BananaOS with a new
kernel needs a matching `mali_kbase.ko` built from that kernel's source with
`scripts/build-mali-kbase.sh` before the app can start.  The ARM userspace
driver is already bundled in the package and does not depend on EasyCast.
The script checks the local module before building and stops with a clear
message if it does not match.
