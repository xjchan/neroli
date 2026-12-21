#!/usr/bin/env python3
"""Draw the Neroli marks as SVG and render their 512px PNG sources.

The project logo is the orange blossom; the app's icon is the 3DS-shaped mark
(a clamshell carrying the same blossom).  Both come from one flower geometry
here, and make-assets.py turns the shelf mark into the runtime/tile icons, the
shelf box art and the Store screen.
"""
from pathlib import Path
import math
import subprocess

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / 'assets'

INK = '#151a21'
CREAM = '#f7f0dc'
AMBER = '#e0a526'
PETAL = '#fffdf5'
GREEN = '#7d9c4d'
DARK = '#1a2231'

# Blossom geometry in a 512x512 design space, flower centre (256, 248).
FLOWER_C = (256, 248)
CENTER_NO_LEAVES = (256, 201)   # bounding-box centres for placement
CENTER_WITH_LEAVES = (256, 237)
PETAL_DIST, PETAL_RX, PETAL_RY = 136, 66, 92
CENTER_R = 82
STROKE = 11
DOT_R, DOT_COUNT = 7, 5
LEAVES = ((222, 404, 26, 50, 26), (290, 404, 26, 50, -26))


def _svg(body):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512" '
            'width="512" height="512">\n' + body + '\n</svg>\n')


def flower_group(tx, ty, scale, leaves, anchor=FLOWER_C):
    """The blossom used by both marks; same numbers at any scale."""
    parts = []
    if leaves:
        for cx, cy, rx, ry, deg in LEAVES:
            parts.append('<ellipse cx="%.1f" cy="%.1f" rx="%.1f" ry="%.1f" fill="%s" '
                         'stroke="%s" stroke-width="%.1f" transform="rotate(%d %.1f %.1f)"/>'
                         % (cx, cy, rx, ry, GREEN, INK, STROKE - 1, deg, cx, cy))
    cx, cy = FLOWER_C
    for i in range(5):
        parts.append('<ellipse cx="%.1f" cy="%.1f" rx="%.1f" ry="%.1f" fill="%s" '
                     'stroke="%s" stroke-width="%.1f" transform="rotate(%d %.1f %.1f)"/>'
                     % (cx, cy - PETAL_DIST, PETAL_RX, PETAL_RY, PETAL, INK, STROKE,
                        i * 72, cx, cy))
    parts.append('<circle cx="%.1f" cy="%.1f" r="%.1f" fill="%s" stroke="%s" '
                 'stroke-width="%.1f"/>' % (cx, cy, CENTER_R, AMBER, INK, STROKE))
    for i in range(DOT_COUNT):
        a = math.radians(-90 + i * 360.0 / DOT_COUNT)
        parts.append('<circle cx="%.1f" cy="%.1f" r="%.1f" fill="%s"/>'
                     % (cx + math.cos(a) * CENTER_R * 0.52,
                        cy + math.sin(a) * CENTER_R * 0.52, DOT_R, CREAM))
    body = '\n'.join(parts)
    return '<g transform="translate(%d %d) scale(%.4f) translate(%d %d)">\n%s\n</g>' % (
        tx, ty, scale, -anchor[0], -anchor[1], body)


def svg_logo():
    """The project logo: the blossom sticker."""
    return _svg(flower_group(256, 256, 1.0, True, CENTER_WITH_LEAVES))


def svg_shelf():
    """The app icon: an open 3DS carrying the same blossom on its top screen.

    The front view keeps the cues that make it read as a 3DS: a wide 5:3 top
    screen over a small 4:3 touch screen, the circle pad and D-pad on the
    left, ABXY on the right, Start/Select/Home below, the hinge with its two
    barrels, the camera above the screen and the 3D slider on the right edge.
    """
    parts = [
        # body
        '<rect x="76" y="28" width="360" height="456" rx="42" fill="%s" '
        'stroke="%s" stroke-width="12"/>' % (CREAM, INK),
        # hinge seam and barrels
        '<line x1="86" y1="250" x2="426" y2="250" stroke="%s" stroke-width="9" '
        'stroke-linecap="round"/>' % INK,
        '<circle cx="92" cy="250" r="7" fill="%s" stroke="%s" stroke-width="5"/>' % (CREAM, INK),
        '<circle cx="420" cy="250" r="7" fill="%s" stroke="%s" stroke-width="5"/>' % (CREAM, INK),
        # camera and notification LED
        '<circle cx="256" cy="44" r="5" fill="%s"/>' % INK,
        '<circle cx="286" cy="44" r="4" fill="%s"/>' % AMBER,
        # top screen, 5:3
        '<rect x="106" y="62" width="300" height="180" rx="14" fill="%s" '
        'stroke="%s" stroke-width="9"/>' % (DARK, INK),
        flower_group(256, 152, 0.38, True, CENTER_WITH_LEAVES),
        # bottom screen, 4:3
        '<rect x="166" y="292" width="180" height="135" rx="12" fill="%s" '
        'stroke="%s" stroke-width="9"/>' % (DARK, INK),
        '<rect x="182" y="306" width="120" height="14" rx="7" fill="%s"/>' % AMBER,
        '<rect x="182" y="330" width="96" height="14" rx="7" fill="%s" opacity="0.75"/>' % AMBER,
        '<rect x="182" y="354" width="72" height="14" rx="7" fill="%s" opacity="0.5"/>' % AMBER,
        '<circle cx="312" cy="390" r="10" fill="none" stroke="%s" stroke-width="6"/>' % AMBER,
        # circle pad
        '<circle cx="118" cy="330" r="15" fill="%s" stroke="%s" stroke-width="7"/>' % (DARK, INK),
        '<circle cx="118" cy="330" r="6" fill="%s" stroke="%s" stroke-width="3"/>' % (CREAM, INK),
        # D-pad
        '<rect x="94" y="384" width="48" height="14" rx="5" fill="%s" '
        'stroke="%s" stroke-width="6"/>' % (DARK, INK),
        '<rect x="111" y="367" width="14" height="48" rx="5" fill="%s" '
        'stroke="%s" stroke-width="6"/>' % (DARK, INK),
        # ABXY
        '<circle cx="392" cy="338" r="9" fill="%s" stroke="%s" stroke-width="6"/>' % (DARK, INK),
        '<circle cx="414" cy="360" r="9" fill="%s" stroke="%s" stroke-width="6"/>' % (DARK, INK),
        '<circle cx="392" cy="382" r="9" fill="%s" stroke="%s" stroke-width="6"/>' % (DARK, INK),
        '<circle cx="370" cy="360" r="9" fill="%s" stroke="%s" stroke-width="6"/>' % (DARK, INK),
        # Start / Select / Home
        '<rect x="206" y="446" width="30" height="10" rx="5" fill="%s" '
        'stroke="%s" stroke-width="5"/>' % (DARK, INK),
        '<rect x="276" y="446" width="30" height="10" rx="5" fill="%s" '
        'stroke="%s" stroke-width="5"/>' % (DARK, INK),
        '<circle cx="256" cy="466" r="8" fill="%s" stroke="%s" stroke-width="5"/>' % (DARK, INK),
        # 3D slider on the right edge
        '<rect x="425" y="150" width="12" height="34" rx="6" fill="%s" '
        'stroke="%s" stroke-width="5"/>' % ('#d9caa4', INK),
    ]
    return _svg('\n'.join(parts))


def main():
    ASSETS.mkdir(exist_ok=True)
    for svg_name, png_name, text in (
            ('neroli-logo.svg', 'icon-512.png', svg_logo()),
            ('neroli-shelf.svg', 'shelf-icon-512.png', svg_shelf())):
        src = ASSETS / svg_name
        src.write_text(text)
        subprocess.run(['rsvg-convert', '-w', '512', '-h', '512',
                        '-o', str(ASSETS / png_name), str(src)], check=True)
        print('wrote', src, 'and', ASSETS / png_name)


if __name__ == '__main__':
    main()
