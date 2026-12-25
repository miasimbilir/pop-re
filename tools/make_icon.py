#!/usr/bin/env python3
"""The program icon: "PoP" in the lettering of the game's own title, RE below it.

Usage: py -3 tools/make_icon.py <TITLE.DAT> [gen]      -> <folder>/pop-re.ico, used by CMakeLists.txt if it is there, and pop-re.png
The letters come from the player's copy (any release), so the icon is made here and is not part of the repository."""
import os
import struct
import sys
from PIL import Image, ImageDraw, ImageFilter

LOGO, LETTER = 54, 15                           # the picture with the game's name and the palette number of its letters
SIZE = 88                                       # the icon is drawn with this many pixels and then enlarged
GROUND, SHADOW = (30, 14, 66), (18, 8, 40)
WHITE, GOLD = ((255, 255, 255), (214, 206, 236)), ((255, 214, 92), (232, 112, 28))       # top and bottom of a letter
R = ('11110', '10001', '10001', '11110', '10100', '10010', '10001')
E = ('11111', '10000', '10000', '11110', '10000', '10000', '11111')


def picture(path, wanted):
    """One picture of the archive as an image of palette numbers (4 bits per pixel)."""
    d = open(path, 'rb').read()
    table = struct.unpack_from('<I', d)[0]
    entries = [struct.unpack_from('<HIH', d, table + 2 + 8 * i) for i in range(struct.unpack_from('<H', d, table)[0])]
    at = next((offset + 1 for number, offset, _ in entries if number == wanted), None)
    if at is None:
        raise SystemExit('%s has no picture %d' % (path, wanted))
    h, w, flags = struct.unpack_from('<3H', d, at)
    stride, p = (w + 1) // 2, at + 6
    total, out = stride * h, bytearray()
    if flags >> 8 != 0xB4:                      # 4 bits per pixel, LZ, column by column
        raise SystemExit('%s: picture %d has an unexpected format %04x' % (path, wanted, flags))
    ring, r, bits = bytearray(1024), 0x3BE, 1
    while len(out) < total:
        if bits == 1:
            bits = d[p] | 0x100
            p += 1
        if bits & 1:
            copy, source = 1, None
        else:
            copy, source = (d[p] >> 2) + 3, (d[p] & 3) << 8 | d[p + 1]
            p += 2
        bits >>= 1
        for k in range(copy):
            byte = d[p] if source is None else ring[(source + k) & 0x3FF]
            out.append(byte)
            ring[r] = byte
            r = (r + 1) & 0x3FF
        p += source is None
    im = Image.new('L', (w, h))
    im.putdata([out[(x // 2) * h + y] >> (0 if x & 1 else 4) & 15 for y in range(h) for x in range(w)])
    return im


def letter(logo, x0, x1, y):
    """The connected white shape that is met first on row y between x0 and x1, as a mask."""
    todo, shape = [next((x, y) for x in range(x0, x1) if logo.getpixel((x, y)) == LETTER)], set()
    while todo:
        x, y = todo.pop()
        if (x, y) in shape or not (0 <= x < logo.width and 0 <= y < logo.height) or logo.getpixel((x, y)) != LETTER:
            continue
        shape.add((x, y))
        todo += [(x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)]
    m = Image.new('L', logo.size)
    for at in shape:
        m.putpixel(at, 255)
    return m.crop(m.getbbox())


def blocks(rows, k):
    m = Image.new('L', (5 * k, 7 * k))
    for y, row in enumerate(rows):
        for x, bit in enumerate(row):
            if bit == '1':
                m.paste(255, (x * k, y * k, x * k + k, y * k + k))
    return m


def word(letters, gap):
    """letters: (mask, how much lower it stands)"""
    m = Image.new('L', (sum(l.width for l, _ in letters) + gap * (len(letters) - 1), max(l.height + down for l, down in letters)))
    x = 0
    for l, down in letters:
        m.paste(l, (x, down), l)
        x += l.width + gap
    return m


def put(icon, m, y, colours):
    """A word in the middle of the icon: dark edge, colour from top to bottom."""
    x = (SIZE - m.width) // 2
    edge = Image.new('L', (m.width + 2, m.height + 2))
    edge.paste(m, (1, 1))
    icon.paste(SHADOW, (x - 1, y - 1), edge.filter(ImageFilter.MaxFilter(3)))
    line = Image.new('RGB', (1, m.height))
    for i in range(m.height):
        line.putpixel((0, i), tuple(round(a + (b - a) * i / (m.height - 1)) for a, b in zip(*colours)))
    icon.paste(line.resize(m.size), (x, y), m)


def main():
    folder = sys.argv[2] if len(sys.argv) > 2 else 'gen'
    logo = picture(sys.argv[1], LOGO)
    p = letter(logo, 148, 156, 20)                              # of PERSIA
    o = letter(logo, 125, 130, 20).resize((17, 15), Image.LANCZOS).point(lambda v: 255 if v > 110 else 0)      # of "of"
    icon = Image.new('RGB', (SIZE, SIZE), GROUND)
    put(icon, word([(p, 0), (o, 12), (p, 0)], 1), 8, WHITE)
    put(icon, word([(blocks(R, 5), 0), (blocks(E, 5), 0)], 6), 48, GOLD)
    big = icon.resize((SIZE * 11, SIZE * 11), Image.NEAREST).resize((1024, 1024), Image.LANCZOS).convert('RGBA')
    corners = Image.new('L', (2048, 2048))
    ImageDraw.Draw(corners).rounded_rectangle((0, 0, 2047, 2047), radius=400, fill=255)
    big.putalpha(corners.resize((1024, 1024), Image.LANCZOS))
    os.makedirs(folder, exist_ok=True)
    big.save(os.path.join(folder, 'pop-re.png'))
    big.save(os.path.join(folder, 'pop-re.ico'), sizes=[(n, n) for n in (16, 24, 32, 48, 64, 128, 256)])


if __name__ == '__main__':
    main()
