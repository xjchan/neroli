# After a BananaOS reinstall

A BananaOS reinstall replaces the root slots and, depending on how the card is
written, `/data` too: the app, its saves, its settings and the 3DS shelf switch
can be gone.  EasyCast's Mali driver (which the app borrows) is gone as well.

The app itself is on the PC (`dist/azahar-<version>-bananaos-aarch64.tar.gz`) and
the saves were backed up before the reinstall:

- `artifacts/backup-20261209/azahar-userdata.tar.gz`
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

   The script waits for the device, puts EasyCast 0.3.1's `mali_kbase.ko` and
   `lib/` on the card at `/data/vendor-gpu/easycast` when no EasyCast is
   installed, checks the module's vermagic against the new kernel, builds the
   package, installs it (`/data/banana/azahar`, the tile and the 3DS shelf
   switch), and restores the backed-up saves and settings.
3. With `--test` it also starts a game through the 3DS shelf's launcher and
   checks the exit path (needs a game in `roms/3ds`; `GAME=` names it).

## If the kernel changed

The app refuses a Mali module built for another kernel (that is the vermagic
check).  EasyCast's 0.3.1 module is for `7.2.7-banana`; a BananaOS with a new
kernel needs a matching EasyCast release (or a module rebuilt for it) before the
app can start.  The script says so and stops.
