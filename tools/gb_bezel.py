#!/usr/bin/env python3
"""gb_bezel.py - makes /NILESWAN/GBBEZEL.BIN, the border picture of the
Game Boy plugin (gbswan, patch 391), from an image.

usage: gb_bezel.py picture.png [GBBEZEL.BIN] [--preview preview.png]
       [--colors N]

The picture is the WonderSwan's whole screen, 224x144 (any other size is
scaled to it): only its two side columns, 32 pixels each, are used; the
middle 160 is where the game is. It becomes WonderSwan tiles of 8x8
pixels (4 columns x 18 rows a side, 144 cells):

- at most 103 different tiles (a tile equal to another one, or to it
  flipped left-right or upside down, is not stored twice);
- at most 6 palettes of 4 colors, each tile with one of them;
- colors of 4 bits a channel (the WonderSwan Color's 12-bit RGB).

The picture is reduced to those limits: first to N colors (--colors, 16
by default; fewer if the palettes do not fit), then each tile to the
palette closest to it. --preview writes how it will look (the middle
left grey). If even 2 colors do not fit in 103 tiles, the picture has
too much detail: it says so and writes nothing.

Copy GBBEZEL.BIN to /NILESWAN on the card; the plugin's menu
(START + Y3 > VIDEO > BORDER) chooses between it and black.
SPDX-License-Identifier: GPL-3.0-or-later
"""
import struct
import sys

from PIL import Image

W, H = 224, 144
SIDES = [(0, 0), (192, 0)]          # the left border's x, the right one's
MAX_TILES = 103
MAX_PALS = 6


def side_cells(img):
    """the 144 cells, as tuples of 64 RGB pixels: 18 rows, left 4 then right 4"""
    px = img.load()
    cells = []
    for r in range(18):
        for x0, _ in SIDES:
            for c in range(4):
                cells.append(tuple(px[x0 + c * 8 + x, r * 8 + y] for y in range(8) for x in range(8)))
    return cells


def to12(c):
    return tuple((v * 15 + 127) // 255 for v in c)


def dist(a, b):
    return sum((x - y) ** 2 for x, y in zip(a, b))


def make_palettes(cells12):
    """at most 6 sets of at most 4 colors covering every cell's colors, or None"""
    sets = sorted({frozenset(c) for c in cells12}, key=len, reverse=True)
    if any(len(s) > 4 for s in sets):
        return None
    pals = []
    for s in sets:
        if any(s <= p for p in pals):
            continue
        best = None
        for p in pals:
            u = p | s
            if len(u) <= 4 and (best is None or len(u) < len(best | s)):
                best = p
        if best is not None:
            pals[pals.index(best)] = best | s
        else:
            pals.append(set(s))
    if len(pals) > MAX_PALS:
        return None
    return [sorted(p) for p in pals]


def reduce_cell(cell12, k):
    """a cell's colors brought to at most k of its own (the nearest kept)"""
    counts = {}
    for c in cell12:
        counts[c] = counts.get(c, 0) + 1
    if len(counts) <= k:
        return cell12
    keep = sorted(counts, key=lambda c: -counts[c])[:k]
    return tuple(min(keep, key=lambda q: dist(c, q)) for c in cell12)


def convert(img, colors):
    # (the sides alone: the middle's colors are not the border's)
    sides = img.copy()
    sides.paste(sides.getpixel((0, 0)), (32, 0, 192, H))
    q = sides.convert('RGB').quantize(colors=colors, method=Image.MEDIANCUT, dither=Image.NONE).convert('RGB')
    cells = [tuple(to12(p) for p in cell) for cell in side_cells(q)]
    for k in (4, 3, 2):
        pals = make_palettes([reduce_cell(c, k) for c in cells])
        if pals:
            return [reduce_cell(c, k) for c in cells], pals
    return None, None


def tile_bytes(idx):
    """64 color indexes (0-3) -> 16 bytes, 2 bits a pixel as the Game Boy's"""
    out = bytearray()
    for y in range(8):
        lo = hi = 0
        for x in range(8):
            v = idx[y * 8 + x]
            lo |= (v & 1) << (7 - x)
            hi |= (v >> 1) << (7 - x)
        out += bytes((lo, hi))
    return bytes(out)


def flips(idx):
    rows = [idx[y * 8:y * 8 + 8] for y in range(8)]
    h = tuple(v for r in rows for v in reversed(r))
    v = tuple(x for r in reversed(rows) for x in r)
    hv = tuple(x for r in reversed(rows) for x in reversed(r))
    return [(idx, 0), (h, 0x4000), (v, 0x8000), (hv, 0xC000)]


def build(cells, pals):
    tiles, where, entries = [], {}, []
    for cell in cells:
        # the palette that has all its colors (the first one: make_palettes)
        p = next(i for i, pal in enumerate(pals) if set(cell) <= set(pal))
        idx = tuple(pals[p].index(c) for c in cell)
        e = None
        for f, bits in flips(idx):
            if (p, f) in where:
                e = where[(p, f)] | bits
                break
        if e is None:
            where[(p, idx)] = len(tiles)
            e = len(tiles)
            tiles.append(idx)
        entries.append(e | (p << 9))
    return tiles, entries


def main():
    args = [a for a in sys.argv[1:]]
    preview = None
    colors = 16
    if '--preview' in args:
        i = args.index('--preview'); preview = args[i + 1]; del args[i:i + 2]
    if '--colors' in args:
        i = args.index('--colors'); colors = int(args[i + 1]); del args[i:i + 2]
    if not args:
        print(__doc__)
        return 2
    src = args[0]
    dst = args[1] if len(args) > 1 else 'GBBEZEL.BIN'
    img = Image.open(src).convert('RGB')
    if img.size != (W, H):
        print('scaled from %dx%d to %dx%d' % (img.size + (W, H)))
        img = img.resize((W, H), Image.LANCZOS)
    for n in range(colors, 1, -1):
        cells, pals = convert(img, n)
        if not cells:
            continue
        tiles, entries = build(cells, pals)
        if len(tiles) <= MAX_TILES:
            break
        print('%d colors: %d tiles (more than %d), trying fewer colors' % (n, len(tiles), MAX_TILES))
    else:
        print('too much detail: does not fit in %d tiles and %d palettes of 4 colors' % (MAX_TILES, MAX_PALS))
        return 1
    out = bytearray(b'GBZ1') + bytes((len(tiles), len(pals), 0, 0))
    for p in range(MAX_PALS):
        pal = pals[p] if p < len(pals) else []
        for i in range(4):
            r, g, b = pal[i] if i < len(pal) else (0, 0, 0)
            out += struct.pack('<H', (r << 8) | (g << 4) | b)
    for e in entries:
        out += struct.pack('<H', e)
    for t in tiles:
        out += tile_bytes(t)
    open(dst, 'wb').write(out)
    ncol = len({c for p in pals for c in p})
    print('%s: %d tiles, %d palettes, %d colors (%d bytes)' % (dst, len(tiles), len(pals), ncol, len(out)))
    if preview:
        pv = Image.new('RGB', (W, H), (128, 128, 128))
        px = pv.load()
        k = 0
        for r in range(18):
            for x0, _ in SIDES:
                for c in range(4):
                    e = entries[k]; k += 1
                    t = tiles[e & 127]; pal = pals[(e >> 9) & 7]
                    for y in range(8):
                        for x in range(8):
                            sx = 7 - x if e & 0x4000 else x
                            sy = 7 - y if e & 0x8000 else y
                            col = pal[t[sy * 8 + sx]]
                            px[x0 + c * 8 + x, r * 8 + y] = tuple(v * 17 for v in col)
        pv.resize((W * 3, H * 3), Image.NEAREST).save(preview)
        print('preview:', preview)
    return 0


if __name__ == '__main__':
    sys.exit(main())
