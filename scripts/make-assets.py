#!/usr/bin/env python3
"""Build the app icon (from assets/icon-512.png) and the Store screen."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'app' / 'runtime' / 'assets'
TILES = ROOT / 'app' / 'tiles'
STORE = ROOT / 'store' / 'apps' / 'neroli'
ICON_SRC = ROOT / 'assets' / 'icon-512.png'


def font(size):
    for path in ('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf',
                 '/usr/share/fonts/TTF/DejaVuSans-Bold.ttf',
                 '/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf'):
        try:
            return ImageFont.truetype(path, size)
        except OSError:
            continue
    return ImageFont.load_default()


def rounded(draw, box, radius, fill, outline=None, width=1):
    draw.rounded_rectangle(box, radius=radius, fill=fill, outline=outline, width=width)


def icon(size=256):
    if not ICON_SRC.is_file():
        raise SystemExit('missing icon source: %s' % ICON_SRC)
    return Image.open(ICON_SRC).convert('RGBA').resize((size, size), Image.LANCZOS)


def screen(width=640, height=480):
    image = Image.new('RGB', (width, height), '#0b1118')
    draw = ImageDraw.Draw(image)
    # the two panels on one wall of light
    rounded(draw, (36, 34, 604, 300), 22, '#2f6f9f', '#79c7ff', 4)
    rounded(draw, (36, 318, 604, 446), 22, '#e8eef4', '#9fb4c8', 4)
    draw.text((320, 150), 'NEROLI', font=font(60), fill='#ffffff', anchor='mm')
    draw.text((320, 220), 'Nintendo 3DS · Vulkan · two screens', font=font(24),
              fill='#d6ecff', anchor='mm')
    draw.text((320, 382), 'Mali-G52 driver · Panfrost restored on exit',
              font=font(18), fill='#1d3a54', anchor='mm')
    return image


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    TILES.mkdir(parents=True, exist_ok=True)
    STORE.mkdir(parents=True, exist_ok=True)
    ic = icon()
    sc = screen()
    ic.save(OUT / 'icon.png')
    sc.save(OUT / 'screen.png')
    ic.save(TILES / 'icon.png')
    sc.save(TILES / 'screen.png')
    ic.save(STORE / 'icon.png')
    sc.save(STORE / 'screen.png')
    print('wrote', OUT / 'icon.png', OUT / 'screen.png')


if __name__ == '__main__':
    main()
