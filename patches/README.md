# Core changes for libmali

The test core adds two ARM-specific blacklists in
`src/video_core/renderer_vulkan/vk_instance.cpp`:

- `VK_KHR_timeline_semaphore`: the libretro loader can expose the extension
  while the matching entry points are null.
- `VK_EXT_external_memory_host`: the same problem, and without this blacklist
  the first frame crashes at `pc=0`.

These are not a claim that the extensions are broken in libmali generally;
they are disabled because the libretro loader path cannot call them safely.
The exact patch is kept in the core source used for the validation; the next
step is to extract it as a standalone patch once the frontend is settled.

## 0001 — 64 MiB upload buffer

`src/video_core/renderer_vulkan/vk_texture_runtime.cpp`'s
`UPLOAD_BUFFER_SIZE` is 512 MiB upstream (clamped to half the driver's heap);
on the RG DS that made the core's RSS ~1 GB at 400x480.  The app builds with
64 MiB (`patches/0001-core-upload-buffer-64mib.patch`), which brought RSS to
~536 MB and the allocation at start from 1.44 s to 1.25 s.  The core is built
by `scripts/build-core.sh`.

## 0002 — bottom screen at its own resolution

`patches/0002-bottom-screen-resolution.patch` adds
`Settings::values.bottom_resolution_factor` (default 1x, 0 = follow the top
screen), the libretro option `citra_bottom_resolution_factor`, and the cache
side that tells which render targets are the bottom screen's.  The cache
learns it from the rows the game copies into each screen's display buffer
(`PicaCore::regs.framebuffer_config[0/1]`), taking the draw's viewport cut
down by an including scissor into account, so games that draw both screens
into one buffer work too.  The bottom screen's image stays at its own scale
through the display transfer and is sampled into the same place in the
presented frame; the frontend only gained the two settings rows.  See
`docs/bottom-screen-1x.md`.

## 0003 — faster save states

`patches/0003-fast-save-states.patch` cuts the 306 MB state's save from 7.1 s
to about 2.5 s on the RG DS.  `SaveStateBuffer` writes the boost archive into a
pre-reserved vector through a custom stream buffer (no 300 MB `ostringstream`
copy), compresses at zstd level 1 on four workers (`CompressDataZSTDParallel`),
and gives the compressor a quarter-size output buffer instead of
`compressBound`'s 300 MB.  `LoadStateBuffer` takes a span and deserializes from
a stream over the decompressed bytes, without the 300 MB string copy; the
libretro entry point no longer copies the compressed state.  The state format
is unchanged (an ordinary zstd frame), so states from before the change still
load; loading takes about 3.8 s.  `AZAHAR_STATE_ZSTD_LEVEL` overrides the compression level for
experiments.  The frontend puts each game's slots in its own folder.

## 0004-external-shared-font

The core prefers a user-supplied `sysdata/shared_font.bin` (ACG/Chinese or
Korean 3DS font) over the built-in open-source replacement.  Chinese fan
translations otherwise render garbage when they use the system font.

## 0005-cia-install

The libretro core exports `neroli_install_cia()`, which installs a CIA into
the app's emulated NAND.  The frontend calls it for a picked `.cia`; `run.py`
calls it for a `.cia` passed from the 3DS shelf.  Encrypted CIAs are refused.
