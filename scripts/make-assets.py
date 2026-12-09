#!/usr/bin/env python3
"""Draw the app's icon and store screen (no game art: it can be redistributed)."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'app' / 'runtime' / 'assets'
TILES = ROOT / 'app' / 'tiles'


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
    image = Image.new('RGB', (size, size), '#0e1620')
    draw = ImageDraw.Draw(image)
    s = size / 256
    rounded(draw, (18 * s, 18 * s, 238 * s, 238 * s), 44 * s, '#16283a')
    # the two panels
    rounded(draw, (42 * s, 40 * s, 214 * s, 132 * s), 16 * s, '#2f6f9f', '#79c7ff', max(1, int(3 * s)))
    rounded(draw, (58 * s, 150 * s, 198 * s, 214 * s), 14 * s, '#e8eef4', '#9fb4c8', max(1, int(3 * s)))
    # 3DS
    draw.text((128 * s, 86 * s), '3DS', font=font(int(44 * s)), fill='#ffffff', anchor='mm')
    draw.text((128 * s, 182 * s), 'VK', font=font(int(30 * s)), fill='#1d3a54', anchor='mm')
    # the A button
    draw.ellipse((186 * s, 190 * s, 214 * s, 218 * s), fill='#e0453e', outline='#ffffff', width=max(1, int(2 * s)))
    return image


def screen(width=640, height=480):
    image = Image.new('RGB', (width, height), '#0b1118')
    draw = ImageDraw.Draw(image)
    # the two panels on one wall of light
    rounded(draw, (36, 34, 604, 300), 22, '#2f6f9f', '#79c7ff', 4)
    rounded(draw, (36, 318, 604, 446), 22, '#e8eef4', '#9fb4c8', 4)
    draw.text((320, 150), 'AZAHAR', font=font(72), fill='#ffffff', anchor='mm')
    draw.text((320, 220), 'Nintendo 3DS · Vulkan · two screens', font=font(24),
              fill='#d6ecff', anchor='mm')
    draw.text((320, 382), 'Mali-G52 vendor driver, Panfrost given back on exit',
              font=font(20), fill='#1d3a54', anchor='mm')
    return image


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    TILES.mkdir(parents=True, exist_ok=True)
    ic = icon()
    sc = screen()
    ic.save(OUT / 'icon.png')
    sc.save(OUT / 'screen.png')
    ic.save(TILES / 'icon.png')
    sc.save(TILES / 'screen.png')
    print('wrote', OUT / 'icon.png', OUT / 'screen.png')


if __name__ == '__main__':
    main()
