#!/usr/bin/env python3
"""Build the app icons and the Store screen.

`assets/icon-512.png` is the project logo (the blossom).  The app's own icon,
the one on the menu's Apps shelf and in the Store, is `assets/shelf-icon-512.png`
(the clamshell carrying the same blossom), so the two stay the same drawing.
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'app' / 'runtime' / 'assets'
TILES = ROOT / 'app' / 'tiles'
STORE = ROOT / 'store' / 'apps' / 'neroli'
LOGO_SRC = ROOT / 'assets' / 'icon-512.png'
SHELF_SRC = ROOT / 'assets' / 'shelf-icon-512.png'
WORDMARK = 'NEROLI'


def font(size):
    for path in ('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',
                 '/usr/share/fonts/TTF/DejaVuSans-Bold.ttf',
                 '/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf'):
        try:
            return ImageFont.truetype(path, size)
        except OSError:
            continue
    return ImageFont.load_default()


def mark(src, size=256):
    if not src.is_file():
        raise SystemExit('missing icon source: %s' % src)
    return Image.open(src).convert('RGBA').resize((size, size), Image.LANCZOS)


def tile_art(width=512, height=512):
    """The shelf art: a square, opaque cream picture with the mark centred.

    GBA DS's shelf art is a square 512 icon with a cream background, and the
    menu's fit of it looks centred in every pose.  A landscape picture on its
    own thumbnail path did not, so this follows the same shape.
    """
    image = Image.new('RGB', (width, height), '#f7f0dc')
    mark = Image.open(SHELF_SRC).convert('RGBA')
    h = height
    w = round(mark.width * h / mark.height)
    mark = mark.resize((w, h), Image.LANCZOS)
    image.paste(mark, ((width - w) // 2, (height - h) // 2), mark)
    return image


def screen(width=640, height=480):
    """The Store/tile art: the shelf mark on a cream card, not a fake pair of screens."""
    image = Image.new('RGB', (width, height), '#0b1118')
    draw = ImageDraw.Draw(image)
    draw.rounded_rectangle((72, 30, 568, 398), 44, '#f7f0dc', '#d9c99d', 3)
    art = mark(SHELF_SRC, 320)
    image.paste(art, (160, 54), art)
    draw.text((320, 438), WORDMARK, font=font(34), fill='#ffcf33', anchor='mm')
    return image


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    TILES.mkdir(parents=True, exist_ok=True)
    STORE.mkdir(parents=True, exist_ok=True)
    # The installer copies runtime/assets/icon.png onto the Apps-shelf tile and
    # box.png is the picture the shelf draws; both are the 3DS-shaped mark.
    icon = mark(SHELF_SRC)
    sc = screen()
    icon.save(OUT / 'icon.png')
    mark(SHELF_SRC, 512).save(OUT / 'box.png')
    tile_art().save(OUT / 'tile.png')
    sc.save(OUT / 'screen.png')
    icon.save(TILES / 'icon.png')
    sc.save(TILES / 'screen.png')
    icon.save(STORE / 'icon.png')
    sc.save(STORE / 'screen.png')
    print('wrote', TILES / 'icon.png', TILES / 'screen.png', '(mark:', SHELF_SRC, ')')


if __name__ == '__main__':
    main()
