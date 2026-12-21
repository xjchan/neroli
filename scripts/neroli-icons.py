#!/usr/bin/env python3
"""Generate BananaOS game icons and gamelist entries for 3DS ROMs.

Reads each .3ds/.cci/.cxi in the ROM directory, finds the SMDH inside the
icon NCCH partition and writes its 48x48 (8x8-tiled, RGB565) large icon as
img/<name>.png, then writes gamelist.xml with the same layout the GBA games
use (path/name/image).  Pure Python: no PIL needed on the handheld.

    python3 neroli-icons.py [/data/roms/3ds]
"""
import os
import struct
import sys
import zlib

ROMDIR = sys.argv[1] if len(sys.argv) > 1 else '/data/roms/3ds'
IMGDIR = os.path.join(ROMDIR, 'img')
SMDH_SMALL = 0x2040  # 24x24 RGB565
SMDH_LARGE = 0x24C0  # 48x48 RGB565


def morton_index(x, y, w):
    """The PICA200 tiled layout: 8x8 tiles, row-major, Morton order inside."""
    tx, ty = x >> 3, y >> 3
    mx, my = x & 7, y & 7
    m = 0
    for i in range(3):
        m |= ((mx >> i) & 1) << (2 * i)
        m |= ((my >> i) & 1) << (2 * i + 1)
    return (ty * (w >> 3) + tx) * 64 + m


def smdh_icon(smdh, large=True):
    w = 48 if large else 24
    off = SMDH_LARGE if large else SMDH_SMALL
    data = smdh[off:off + w * w * 2]
    if len(data) < w * w * 2:
        return None
    rgb = bytearray(w * w * 3)
    for y in range(w):
        for x in range(w):
            i = morton_index(x, y, w) * 2
            v = data[i] | (data[i + 1] << 8)
            r = ((v >> 11) & 0x1F) * 255 // 31
            g = ((v >> 5) & 0x3F) * 255 // 63
            b = (v & 0x1F) * 255 // 31
            p = (y * w + x) * 3
            rgb[p:p + 3] = bytes((r, g, b))
    return w, rgb


def write_png(path, w, h, rgb):
    def chunk(t, d):
        c = t + d
        return struct.pack('>I', len(d)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)
    raw = b''.join(b'\x00' + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 9)))
        f.write(chunk(b'IEND', b''))


def read_smdh(path):
    """Walk the NCSD partitions, find a NCCH whose ExeFS holds icon.bin."""
    with open(path, 'rb') as f:
        head = f.read(0x200)
        if head[0x100:0x104] != b'NCSD':
            return None
        parts = []
        for i in range(8):
            off, size = struct.unpack_from('<II', head, 0x120 + i * 8)
            parts.append((off * 0x200, size * 0x200))
        for off, size in parts:
            if not size:
                continue
            f.seek(off)
            ncch = f.read(0x200)
            if ncch[0x100:0x104] != b'NCCH':
                continue
            exefs = struct.unpack_from('<I', ncch, 0x1A0)[0] * 0x200
            if not exefs:
                continue
            f.seek(off + exefs)
            eh = f.read(0x200)
            for j in range(8):
                name, fo, fs = struct.unpack_from('<8sII', eh, j * 0x10)
                if name.startswith(b'icon'):
                    f.seek(off + exefs + 0x200 + fo)
                    d = f.read(fs)
                    if d[:4] == b'SMDH':
                        return d
    return None


def xml_escape(s):
    return s.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')


def main():
    os.makedirs(IMGDIR, exist_ok=True)
    games = []
    for name in sorted(os.listdir(ROMDIR)):
        if not name.lower().endswith(('.3ds', '.cci', '.cxi')):
            continue
        path = os.path.join(ROMDIR, name)
        smdh = read_smdh(path)
        if not smdh:
            print('no SMDH:', name, file=sys.stderr)
            continue
        icon = smdh_icon(smdh)
        if not icon:
            print('bad icon:', name, file=sys.stderr)
            continue
        w, rgb = icon
        base = name
        for ext in ('.dec.3ds', '.3ds', '.cci', '.cxi'):
            if base.lower().endswith(ext):
                base = base[:-len(ext)]
                break
        img = base + '.png'
        write_png(os.path.join(IMGDIR, img), w, w, rgb)
        games.append((name, base, img))
        print('icon:', name, '->', img)
    with open(os.path.join(ROMDIR, 'gamelist.xml'), 'w', encoding='utf-8') as f:
        f.write("<?xml version='1.0' encoding='utf-8'?>\n<gameList>\n")
        for name, title, img in games:
            f.write("\t<game>\n")
            f.write("\t\t<path>./%s</path>\n" % xml_escape(name))
            f.write("\t\t<name>%s</name>\n" % xml_escape(title))
            f.write("\t\t<image>./img/%s</image>\n" % xml_escape(img))
            f.write("\t</game>\n")
        f.write("</gameList>\n")
    print('gamelist:', len(games), 'games')


if __name__ == '__main__':
    main()
