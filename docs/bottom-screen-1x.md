# Bottom screen at 1x / per-screen resolution

Goal: keep the bottom screen at 1x while the top screen uses its own resolution
factor, and let the two be set separately.  Games whose bottom screen is mostly
2D UI then save GPU time and memory, while the top screen keeps its resolution.

## Settings

- Core: `Settings::values.bottom_resolution_factor` (`1.f` default, `0` means
  "same as the top screen"), with the generated key `bottom_resolution_factor`.
- Libretro: `citra_bottom_resolution_factor`, values `1`, `1.5`, `2`, `3`,
  default `1` (`1x (Native 320x240)`).
- App: the settings screen shows two rows, `分辨率(上)` / `分辨率(下)`
  (`Resolution (top)` / `Resolution (bottom)`) in the Display section.  The
  rows write `citra_resolution_factor` and `citra_bottom_resolution_factor` to
  `userdata/config/azahar.conf`, and a change is applied without restarting
  the game.
- `RendererBase::GetBottomResolutionScaleFactor()` returns the bottom factor,
  or the top factor when the bottom setting is `0` or the renderer is not
  Vulkan.  Dynamic resolution lowers the top factor (and the bottom's only
  when it follows the top); an explicit bottom factor stays as set.

## Finding the bottom screen's render targets

The Pica framebuffer registers do not say which screen a draw is for.  A game
can render both screens into one buffer, one after the other, each through its
own viewport, and can draw the bottom screen through a top-screen-sized
viewport with a scissor.  Going by the buffer address alone is therefore not
enough.

The cache learns it from what the game does with each picture:

- `PicaCore::regs.framebuffer_config[0/1]` names the display buffers of the top
  and bottom screens; `SetScreenBuffers` hands the array to the cache.
  `NoteScreenBuffers` remembers the four left/right addresses of each screen
  and how many bytes each buffer spans (a game names a buffer when it shows
  it, a frame after copying into it).
- A display transfer (or texture copy) into one of those buffers is that
  screen's picture.  `NoteCopiedOut` remembers the rows of the source buffer
  that were copied, and for which screen, for 30 frames.
- `GetFramebufferSurfaces` takes the draw's actual area (viewport cut down by
  an including scissor, `DrawnArea`) and maps it to the buffer's rows.  A draw
  whose rows were copied to the bottom screen's display buffer, and not also
  to the top's, is rendered at `bottom_resolution_factor`; anything else keeps
  the top screen's scale.  A draw directly into a shown display buffer is
  classified by that buffer.
- The chosen scale is part of the cache's last-target key, so the top and
  bottom uses of one buffer are separate targets at their own scales.  The
  two images are brought up to date with a blit when needed; a draw that
  overwrites all of its colour target is not brought the other screen's
  picture first (`color_overwritten`), which keeps the common "clear each
  screen every frame" case cheap.
- `CopySurface` does not grow a bottom-scale image to the top screen's scale
  when the two screens share a buffer; without that the 1x image would turn
  into a 2x one on its first fill and the scale would churn every frame.

## Presentation

The frontend still crops the core's frame by `w / 400` (the top screen's
scale): the bottom screen is drawn into the same 320x240 region of the layout
and sampled from its 1x image, so it looks native and slightly soft when the
top is 2x or 3x.  No frontend cropping change is needed; only the menu rows
were added.

## Validation

Built with `scripts/build-core.sh` and `scripts/build-native.sh`, installed in
`/data/azahar-test` on the RG DS (Mali driver, 400x480, `citra_texture_filter
= none`).  The core logs `Screens in 300 VBlanks: top ...x, bottom ...x;
rendered at the top screen's scale ... times, at the bottom screen's ...`
when the two scales differ; `AZAHAR_BOTTOM_DEBUG=1` additionally logs every
picture copied into a screen's display buffer.

Mario 3D Land title screen, 900 frames (the last 300-VBlank window is quoted;
the first window is boot):

| top | bottom | bottom render target | GPU ms/VBlank | FPS |
|---|---|---|---|---|
| 2x | 1x | 240x320 | 5.59 | 57.8 |
| 2x | 2x | 480x640 | 8.06 | 58.3 |
| 3x | 1x | 240x320 | 15.24–19.03 | 48.7 |
| 3x | 3x | 720x960 | 18.21–21.93 | 46.3 |

So the bottom screen at 1x saves about 2.5 ms of GPU a VBlank at 2x and 3–4 ms
at 3x.  At 2x the frame is limited by the core's CPU (~18 ms) and the
presenter, so the FPS barely moves; at 3x the saving is about 5% FPS, with the
frontend's own 4.4 ms KMS blit and the core CPU now the larger costs.  One
in-game 3x comparison (same input pad) measured 55.9 FPS at 3x/1x against 49.9
at 3x/3x, but those runs reached different game states, so treat it as
directional only.

Visual checks with `VK_KMS_DUMP`: the bottom title/boot UI at 1x is crisp and
correctly placed; at 2x (with the top at 1x) it is sharp, which also confirms
the two rows are independent.  The in-game quick menu changed
`citra_bottom_resolution_factor` from 1x to 1.5x without restarting the game:
the frontend logged `SETTINGS: citra_bottom_resolution_factor = 1.5` and wrote
the config, and the next core window reported `top 2x, bottom 1.5x`; the bottom
render target became 360x480.  All runs shut down with `exited rc=0` and
Panfrost was restored.

The settings screen showed the two rows (`分辨率(上)` = 2x, `分辨率(下)` = 1x)
with the bottom row selected.
