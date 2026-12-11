# Settings

The app has an in-app settings screen (BananaDS-style: it pauses the game, draws
on both panels and reads the gamepad itself).  Its own labels are **Chinese** in
BananaDS's fonts (PixelifySans for Latin, Fusion Pixel 12 px for Chinese, 1-bit
tables in `ui_font.h` from `scripts/make-ui-font.py`); the list scrolls at 30 px
rows.  The `Language` row is the **emulated 3DS system language** (in-game
text), not this screen.

- The menu takes touch on the bottom panel (tap tiles/slots/rows; tap the bars
  to set volume/brightness; the settings rows change on the left/right half).
- **In a game: the function key** (Menu/F), or Select+Start, opens the **quick
  menu** in BananaDS's style: 继续游戏, 保存游戏, 读取游戏, 快捷设置, 重启游戏, 退出游戏, and the
  亮度 row; 退出游戏 is the one that quits, so **R stays the game's R shoulder**.
- 保存/读取: **每个游戏独立** 8 个槽位, each with a 256x384 picture and date
  (`userdata/states/<rom-name>-<hash>/slotN.state` + `slotN.pic`); saving over
  a used slot asks.  The old shared `userdata/states/slotN.*` files are moved
  into the folder of the first game started after the update (they could only
  have belonged to one game).  A save of a 306 MB state takes about 2.5 s
  (17–19 MB on the card, zstd level 1 on four workers); loading takes about
  3.8 s.
- 快捷设置: 音量 (ALSA `Master`), 亮度 (the panels' backlights, percent) and
  游戏设置 (the settings screen below); B returns to the main page.
- 重启 and 退出 ask first; 退出 quits to the shelf.
- The picker's **Start** opens the settings screen before a game.
- **In the picker** (the tile with no game): **Start** opens it, B goes back,
  A starts the chosen game.
- UP/DOWN choose a row, LEFT/RIGHT (or A) change the value, **B saves and
  closes**.  The file is `userdata/config/neroli.conf` (NEROLI_CONFIG), one
  `key = value` per line.

The quick menu uses the core's libretro save states, eight per game; the picture is
the last frame (top screen over the bottom one).  The function key (BTN_MODE, the
same as BananaOS's F) is the menu key; R is left to the game.

The app's own menu follows BananaOS's system language (`language` in
`/data/banana/settings.conf`: `zh-cn`/`zh-*` → Chinese, otherwise English;
`NEROLI_LANG` overrides it).  The `Language` row sets `citra_language_value`
for the emulated 3DS; games read
it when they start, so quit and relaunch a game after changing it.  The app's
own screen stays Chinese.

The `citra_*` keys are the core's libretro variables.  On a change the frontend
answers `GET_VARIABLE_UPDATE`, and the core re-reads them and applies what it
can on the next frame; the core's own option descriptions say when a setting
needs a restart (CPU JIT, system model).  `app_*` options are the frontend's
and apply at once.

| Key | Values | Default |
|---|---|---|
| `citra_resolution_factor` | `1`, `1.5`, `2`, `3` | `1` |
| `citra_bottom_resolution_factor` | `1`, `1.5`, `2`, `3` | `1` |
| `citra_texture_filter` | `none`, `Bicubic`, `ScaleForce`, `xBRZ`, `MMPX` | `none` |
| `citra_is_new_3ds` | `New 3DS`, `Old 3DS` | `New 3DS` |
| `citra_region_value` | `Auto`, `Japan`, `USA`, `Europe`, `Australia`, `China`, `Korea`, `Taiwan` | `Auto` |
| `citra_language_value` | `English`, `Japanese`, …, `Simplified Chinese` | `English` |
| `citra_cpu_clock_percentage` | `50`, `75`, `100`, `125`, `150`, `200` | `100` |
| `citra_use_cpu_jit` | `enabled`, `disabled` | `enabled` |
| `citra_use_disk_shader_cache` | `enabled`, `disabled` | `enabled` |
| `citra_audio_emulation` | `hle`, `lle`, `lle_multithread` | `hle` |
| `citra_analog_function` | `c_stick_and_touchscreen`, `touchscreen_pointer`, `c_stick` | `c_stick_and_touchscreen` |
| `citra_analog_deadzone` | `0`, `5`, `10`, `15`, `20`, `30` | `15` |
| `citra_enable_touch_pointer_timeout` | `enabled`, `disabled` | `enabled` |
| `app_swap_screens` | `off`, `on` | `off` |
| `app_stretch` | `off`, `on` | `off` |
| `app_show_fps` | `off`, `on` | `off` |
| `app_low_latency` | `off`, `on` | `off` |

Touch: the bottom panel's touchscreen (Goodix on `fe5e0000.i2c`; `NEROLI_TOUCH`
is `BANANA_TOUCH`, and `VK_KMS_TOUCH` overrides the node) is read as
`RETRO_DEVICE_POINTER` and mapped onto the bottom screen (320x240 at 40,240 of
the core's 400x480 frame).  The core's touch cursor (a small crosshair) follows
it: `Touch cursor` = `On (4 s)` hides it after four seconds (the core's own
timeout), `Off (always)` keeps it.

Notes:

- The two resolution rows are independent: `分辨率(上)` is the top screen's
  internal resolution, `分辨率(下)` the bottom screen's.  The bottom defaults
  to 1x, so a 2x or 3x top screen costs only the top screen's pixels; the
  bottom is still drawn into the same place in the frame and appears native
  (slightly soft).  The core finds the bottom screen's render targets from the
  display buffers the game copies each screen into (see `bottom-screen-1x.md`),
  so the setting applies to games that draw both screens into one buffer too.
- `app_swap_screens` puts the 3DS top screen on the other panel (by default the
  top screen is on DSI-2, the bottom on DSI-1).
- `app_show_fps` draws the frame rate (one decimal) in the top panel's corner
  while playing.
- `app_low_latency` (for rhythm games) halves the ALSA audio buffer (170 ms to
  85 ms) and makes the presenter wait for each frame's blit and flip it at
  once, instead of flipping the previous frame: about one frame (~16.7 ms)
  less display latency, at the cost of a repeated frame when a vblank is
  missed. The `NEROLI_AUDIO_MS` and `NEROLI_AUDIO_FILL` variables still
  override the audio side.
- `app_stretch` fills each panel with its screen instead of keeping the screen's
  aspect ratio (black bars for the 5:3 top screen by default).
- The core's screen upscaling (`citra_screen_upscaling`) is not offered: with
  SGSR on, the core's presented image no longer matches the frontend's fixed
  400x480 split, and the panels showed wrong crops.  It stays `off`.
- The settings screen draws the same 8x8 font as the picker; CJK labels are
  not available.

## Chinese/Korean fonts

Azahar's built-in shared font is Latin/Japanese only.  Some Chinese fan
translations need the ACG/Chinese or Korean 3DS shared font, otherwise their
text renders as garbage.  Put the user's `shared_font.bin` (the same file the
3DS font tool uses) in:

```text
userdata/system/shared_font.bin
```

`run.py` copies it to the core's sysdata (`userdata/save/Azahar/sysdata/`) at
launch; the core prefers it over the built-in font.  The file is user-supplied
and is not part of the package.

### Installing a font from the card

Copy the font tool's `shared_font.bin` to:

```text
roms/3ds/fonts/shared_font.bin
```

Then start Neroli once.  `run.py` validates it and copies it to
`userdata/system/shared_font.bin` and the core's `sysdata`; no SSH is needed.
The same works with `roms/3ds/shared_font.bin`.

## Latency

The sound path follows Peel's GL frontend: the core's audio is resampled to
48 kHz into an ALSA buffer of 170 ms by default, kept about 80 ms full. The
playback rate is nudged by +/-1% to absorb clock drift; when a hitch drains
the buffer below 52 ms, a pitch period from recent output is inserted instead
of letting the device underrun. A real underrun restarts with silence and a
fade.

- `NEROLI_AUDIO_MS` — the ALSA buffer in ms (5–500, default 170; 85 with
  `app_low_latency`);
- `NEROLI_AUDIO_FILL` — the target queue in 48 kHz frames (256 or more,
  default 3840, i.e. 80 ms).

`AUDIO: xrun` lines in the launcher log mean it really ran out of samples; the
startup line and the final `AUDIO:` line report the buffer and queue settings.

Input is read straight from evdev with no buffering, but the core samples it
once a frame.  The presenter flips the previous frame, which adds about one
frame (16.7 ms) of display latency.
