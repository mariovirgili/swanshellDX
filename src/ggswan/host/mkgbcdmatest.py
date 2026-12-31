#!/usr/bin/env python3
"""Makes a Game Boy Color test ROM for the DMAs to the maps (HDMA1-5), made
for patch 601's copy of a DMA that changed nothing (gbc/core/gbf_hw.c,
gbc_dma): the same DMA again and again, in both video banks, from the ROM
and from the work RAM, with everything that can change a map between two
of them - another DMA (longer, shorter, one that changes only the
attributes' priority bits, one across the ROM's bank boundary, one that
starts in the patterns, one past the video memory's end), single writes,
the copying and filling loops, Donkey Kong Country's map loops, the
source's bytes, the work RAM's bank (copied, then mapped), LCDC's bit 4,
an HBlank DMA. After each step the program reads the maps back in both
banks and leaves a checksum (two bytes a bank, C000h up); at the end it
compares them with what this script worked out from the Game Boy's rules
alone and makes the screen green (all the same) or red; CFF0h = A5h or
5Ah, CFF1h-CFF2h where the first wrong one is.
  mkgbcdmatest.py dmatest.gbc
  GBRUN_GBTIME=1 GBRUN_DUMPW=a.bin gbrun.py gbcswan.elf dmatest.gbc 400
  mkgbcdmatest.py --check a.bin
SPDX-License-Identifier: GPL-3.0-or-later"""
import sys

rom = bytearray([0xFF]) * 0x8000
# (EDGE and R_A0, one after the other across the boundary of the ROM's
# banks, have no bit that an attribute does not keep)
R_A0, R_T0, R_A1, R_T1, R_A2, EXP, EDGE = 0x4000, 0x4800, 0x5000, 0x5800, 0x6000, 0x3000, 0x3E00
for i in range(0x800):
    rom[R_T0 + i] = (i * 7 + 3) & 0xFF
    rom[R_A0 + i] = (i * 5 + 1) & 0x6F                              # (no priority bit; bit 4 is not kept by the Color)
    rom[R_A1 + i] = rom[R_A0 + i] | (0x80 if i % 3 == 0 else 0)     # (the same but for the priority bit)
    rom[R_T1 + i] = (i * 13 + 0x21) & 0xFF
    rom[R_A2 + i] = ((i * 3 + 2) & 0x6F) | (0x80 if i % 5 == 0 else 0)
for i in range(0x200):
    rom[EDGE + i] = ((i * 11 + 9) & 0x6F) | (0x80 if i % 4 == 1 else 0)
RES, W_T, W_A, W_B, TAB, W_D, W_T2, FLAG = 0xC000, 0xC200, 0xC500, 0xC800, 0xC900, 0xCA00, 0xCC00, 0xCFF0
M0, P, PN = 0x9800, 0x9A60, 0x0260
FULL, MID = (0x9800, 0x0800), (0x9A40, 0x02C0)

# the model: the Game Boy's memory as its rules say
vram = [bytearray(0x2000), bytearray(0x2000)]
w0 = bytearray(0x1000)
wx = [bytearray(0x1000) for _ in range(8)]
state = {'svbk': 1, 'vbk': 0}
def rd(a):
    if a < 0x8000: return rom[a]
    if 0x8000 <= a < 0xA000: return vram[state['vbk']][a - 0x8000]
    if 0xC000 <= a < 0xD000: return w0[a - 0xC000]
    if 0xD000 <= a < 0xE000: return wx[state['svbk']][a - 0xD000]
    raise ValueError(hex(a))
def wr(a, v):
    if 0x8000 <= a < 0xA000: vram[state['vbk']][a - 0x8000] = v
    elif 0xC000 <= a < 0xD000: w0[a - 0xC000] = v
    elif 0xD000 <= a < 0xE000: wx[state['svbk']][a - 0xD000] = v
    else: raise ValueError(hex(a))

code = []
expect = []         # (name, bank, checksum)
def e(*b): code.extend(b)
def vbk(b):
    e(0x3E, b, 0xE0, 0x4F); state['vbk'] = b
def svbk(b):
    e(0x3E, b, 0xE0, 0x70); state['svbk'] = b or 1
def frames(n):
    for _ in range(n): e(0x76, 0x00)                        # halt / nop: to the next vertical blank
def dma(b, src, dst, n, hblank=False):
    vbk(b)
    for reg, v in ((0x51, src >> 8), (0x52, src & 0xFF), (0x53, (dst >> 8) & 0x1F), (0x54, dst & 0xFF),
                   (0x55, ((n >> 4) - 1) | (0x80 if hblank else 0))):
        e(0x3E, v, 0xE0, reg)
    data = [rd(src + i) for i in range(n)]
    for i in range(n): vram[b][(dst - 0x8000 + i) & 0x1FFF] = data[i]
    if hblank: frames(3)                                    # (it would still be going: a write of HDMA5 would stop it)
def poke(a, v, b=None):
    if b is not None: vbk(b)
    e(0x3E, v, 0xEA, a & 0xFF, a >> 8); wr(a, v)
def copy16(src, dst, n, b=None):
    if b is not None: vbk(b)
    e(0x21, src & 0xFF, src >> 8, 0x11, dst & 0xFF, dst >> 8, 0x01, n & 0xFF, n >> 8)
    e(0x2A, 0x12, 0x13, 0x0B, 0x78, 0xB1, 0x20, 0xF8)
    for i in range(n): wr(dst + i, rd(src + i))
def copy8(src, dst, n, b):
    vbk(b)
    e(0x21, src & 0xFF, src >> 8, 0x11, dst & 0xFF, dst >> 8, 0x06, n)
    e(0x2A, 0x12, 0x13, 0x05, 0x20, 0xFA)
    for i in range(n): wr(dst + i, rd(src + i))
def fill(dst, n, v, b):
    vbk(b)
    e(0x21, dst & 0xFF, dst >> 8, 0x3E, v, 0x06, n)
    e(0x22, 0x05, 0x20, 0xFC)
    for i in range(n): wr(dst + i, v)
def maprow(tab, dst, n, b):
    # Donkey Kong Country's row: a table of two bytes an entry
    vbk(b)
    assert (tab & 0xFF) + 2 * n <= 0x100 and (dst & 0xFF) + n <= 0x100
    e(0x21, tab & 0xFF, tab >> 8, 0x11, dst & 0xFF, dst >> 8, 0x06, n)
    e(0x2A, 0x2C, 0x12, 0x1C, 0x05, 0x20, 0xF9)
    for i in range(n): wr(dst + i, rd(tab + 2 * i))
def mapcol(tab, dst, n, b):
    # ... and its column: DE 32 on
    vbk(b)
    assert (tab & 0xFF) + 2 * n <= 0x100
    e(0x21, tab & 0xFF, tab >> 8, 0x11, dst & 0xFF, dst >> 8, 0x06, n)
    e(0x2A, 0x2C, 0x12, 0x7B, 0xC6, 0x20, 0x5F, 0x7A, 0xCE, 0x00, 0x57, 0x05, 0x20, 0xF2)
    for i in range(n): wr(dst + 32 * i, rd(tab + 2 * i))
def cks(data):
    d = el = 0
    for a in data:
        s = a + el; el = s & 0xFF
        t = (d + (s >> 8)) & 0xFF
        d = ((t << 1) | (t >> 7)) & 0xFF
    return d << 8 | el
CKS = 0x0080        # (the routine's place: below)
def check(name, area):
    lo, n = area
    for b in (0, 1):
        res = RES + 2 * len(expect)
        assert res + 2 <= W_T
        vbk(b)
        e(0x21, lo & 0xFF, lo >> 8, 0x01, n & 0xFF, n >> 8, 0xCD, CKS & 0xFF, CKS >> 8)
        e(0x7B, 0xEA, res & 0xFF, res >> 8, 0x7A, 0xEA, (res + 1) & 0xFF, (res + 1) >> 8)
        expect.append((name, b, cks(vram[b][lo - 0x8000:lo - 0x8000 + n])))

# ---- the program
e(0xF3, 0x31, 0xE0, 0xCF)                               # di / ld sp, CFE0
e(0x3E, 0x91, 0xE0, 0x40)                               # LCDC: on, the patterns from 8000h, the map at 9800h
e(0x3E, 0x01, 0xE0, 0xFF, 0xAF, 0xE0, 0x0F, 0xFB)       # IE = the vertical blank, IF = 0, ei
copy16(R_T0 + PN, W_T, PN)
copy16(R_A0 + PN, W_A, PN)
copy16(R_A1 + 0x280, W_B, 0x40)                         # (W_B: what 9A80h has, but for the priority bits)
for i in range(4): poke(W_B + i, rd(W_B + i) | 0x80)
for i in range(0x40): assert rd(W_B + i) & 0x6F == rd(W_A + 0x20 + i)
copy16(R_T1 + 0x100, W_D, 0x40)
for k in range(16):
    poke(TAB + 2 * k, (k % 8) | (0x80 if k & 1 else 0) | (0x20 if k % 3 == 0 else 0))
    poke(TAB + 2 * k + 1, 0xEE)

def both(t, a, n=1):
    for _ in range(n):
        dma(0, t, M0, 0x800); dma(1, a, M0, 0x800)
# both maps, whatever they had; again (the copies are made); again (passed over)
both(R_T0, R_A0); check('both maps filled', FULL)
both(R_T0, R_A0, 2); check('the same again, twice', FULL)
# the screen's part from the work RAM, the same bytes
for _ in range(2): dma(0, W_T, P, PN)
for _ in range(2): dma(1, W_A, P, PN)
check('the screen from the work RAM, the same bytes', MID)
# bank 1: only the priority bits change, the whole map
dma(1, R_A1, M0, 0x800); check('only the priority bits change', FULL)
dma(1, R_A1, M0, 0x800); check('... again', MID)
dma(1, R_A0, M0, 0x800); check('... and back', FULL)
dma(1, R_A0, M0, 0x800); dma(1, R_A0, M0, 0x800); check('... again, twice', MID)
# a shorter DMA changes only priority bits inside the longer one's area
dma(1, W_B, 0x9A80, 0x40); check('a short DMA sets priority bits', MID)
dma(1, R_A0, M0, 0x800); check('the long one clears them', MID)
dma(1, W_B, 0x9A80, 0x40); dma(1, W_B, 0x9A80, 0x40); dma(1, R_A0, M0, 0x800); dma(1, W_B, 0x9A80, 0x40)
check('short, short, long, short', MID)
dma(1, R_A0, M0, 0x800); check('long', MID)
# single writes
poke(0x9A70, 0x55, 0); check('a tile written', MID); dma(0, R_T0, M0, 0x800); check('... the DMA puts it back', MID)
poke(0x9A71, 0x85, 1); check('an attribute written', MID); dma(1, R_A0, M0, 0x800); check('... the DMA puts it back', MID)
poke(0x9C10, 0x66, 0); poke(0x9C11, 0x06, 1); check('the other map written', MID)
both(R_T0, R_A0); check('... the DMAs put it back', MID)
# the screen's DMA made the copy's, then its source changes
poke(0x9A60, rd(W_T) ^ 0xFF, 0)
for _ in range(3): dma(0, W_T, P, PN)
check('the screen, three times after a write', MID)
x = rd(W_T + 5); poke(W_T + 5, x ^ 0x40); dma(0, W_T, P, PN); check('its source changes', MID)
poke(W_T + 5, x)
for _ in range(3): dma(0, W_T, P, PN)
check('... and back', MID)
vbk(1); poke(0x9A60, rd(W_A) ^ 0x01)
for _ in range(3): dma(1, W_A, P, PN)
check('the attributes, three times after a write', MID)
x = rd(W_A + 7); poke(W_A + 7, x ^ 0x80); dma(1, W_A, P, PN); check('a priority bit changes in their source', MID)
y = rd(W_A + 9); poke(W_A + 9, y ^ 0x01); dma(1, W_A, P, PN); check('a palette changes in their source', MID)
poke(W_A + 7, x); poke(W_A + 9, y)
for _ in range(3): dma(1, W_A, P, PN)
check('... and back', MID)
# a short DMA of priority bits outside the copy's area: the copy's DMA after it
dma(1, R_A1, 0x9800, 0x40); check('priority bits elsewhere', FULL)
dma(1, W_A, P, PN); dma(1, R_A1, 0x9800, 0x40); dma(1, W_A, P, PN); check('... and the attributes again', FULL)
dma(1, R_A0, 0x9800, 0x40); check('... and back', FULL)
# another destination, another source with the same bytes
dma(0, W_T, 0x9800, PN); check('the screen to another place', FULL)
dma(0, R_T0, M0, 0x800); check('... the long DMA puts it back', FULL)
copy16(W_T, W_T2, PN)
for _ in range(2): dma(0, W_T2, P, PN)
for _ in range(2): dma(0, W_T, P, PN)
check('the same bytes from another source', MID)
# Crystalis's way: the screen, then a short DMA for its status bar
dma(0, W_D, 0x9C40, 0x40); check('a short DMA that changes tiles', MID)
dma(0, W_T, P, PN); check('... the screen puts them back', MID)
for _ in range(2): dma(0, W_D, 0x9C40, 0x40)
for _ in range(2): dma(0, W_T, P, PN)
dma(0, W_D, 0x9C40, 0x40); check('short, short, screen, screen, short', MID)
dma(0, W_T, P, PN); check('screen', MID)
# the loops that write the maps
copy8(R_T1 + PN, P, 32, 0); check('a copying loop to the tiles', MID); dma(0, W_T, P, PN); check('... back', MID)
copy8(R_A1 + PN, P, 32, 1); check('a copying loop to the attributes', MID); dma(1, W_A, P, PN); check('... back', MID)
fill(0x9B00, 16, 0x99, 0); check('a filling loop to the tiles', MID); dma(0, W_T, P, PN); check('... back', MID)
fill(0x9B00, 16, 0x87, 1); check('a filling loop to the attributes', MID); dma(1, W_A, P, PN); check('... back', MID)
maprow(TAB, 0x9A80, 16, 0); check('a map row of tiles', MID); dma(0, W_T, P, PN); check('... back', MID)
maprow(TAB, 0x9A80, 16, 1); check('a map row of attributes', MID); dma(1, W_A, P, PN); check('... back', MID)
mapcol(TAB, 0x9A61, 8, 0); check('a map column of tiles', MID); dma(0, W_T, P, PN); check('... back', MID)
mapcol(TAB, 0x9A61, 8, 1); check('a map column of attributes', MID); dma(1, W_A, P, PN); check('... back', MID)
# both banks change (the tiles' entries wait for the attributes')
dma(0, R_T1, M0, 0x800); dma(0, R_T1, M0, 0x800); dma(1, R_A2, M0, 0x800); dma(0, R_T1, M0, 0x800); dma(1, R_A2, M0, 0x800)
check('new tiles twice, new attributes, both again', FULL)
dma(0, R_T0, M0, 0x800); frames(1); dma(0, R_T0, M0, 0x800); dma(1, R_A0, M0, 0x800); dma(1, R_A0, M0, 0x800)
check('the first ones, a frame between', FULL)
both(R_T1, R_A2); both(R_T0, R_A0); both(R_T0, R_A0); check('there and back, and again', FULL)
# the patterns the tiles' numbers are for (LCDC bit 4)
e(0x3E, 0x81, 0xE0, 0x40); dma(0, R_T0, M0, 0x800); dma(0, R_T0, M0, 0x800); check('the patterns from 8800h', MID)
dma(0, R_T1, M0, 0x800); e(0x3E, 0x91, 0xE0, 0x40); dma(0, R_T1, M0, 0x800); check('new tiles, from 8000h again', FULL)
dma(0, R_T0, M0, 0x800); dma(0, R_T0, M0, 0x800); check('the first ones', FULL)
# DMAs that leave no copy: across the ROM's bank boundary, from the patterns on, past the end
for _ in range(3): dma(0, 0x3F00, P, 0x200)
check('across the boundary of the ROM\'s banks, three times', MID)
for _ in range(2): dma(0, W_T, P, PN)
check('... the screen', MID)
for _ in range(2): dma(1, 0x3F00, P, 0x200)
check('the same to the attributes', MID)
for _ in range(2): dma(1, W_A, P, PN)
check('... the attributes', MID)
dma(0, EDGE, 0x9700, 0x200); dma(1, EDGE, 0x9700, 0x200); check('from the patterns into the maps', FULL)
both(R_T0, R_A0); check('... back', FULL)
dma(1, EDGE + 0x100, 0x9FF0, 0x20); dma(0, EDGE + 0x100, 0x9FF0, 0x20); check('past the video memory\'s end', FULL)
both(R_T0, R_A0, 2); check('... back', FULL)
dma(1, EDGE + 0x100, 0x9FF0, 0x20); dma(1, R_A0, M0, 0x800); check('past the end and the long one', FULL)
# an HBlank DMA
poke(0x9A62, rd(W_T + 2) ^ 0x0F, 0)
dma(0, W_T, P, PN, True); check('an HBlank DMA after a write', MID)
dma(0, W_T, P, PN, True); dma(0, W_T, P, PN); check('... again, and a general one', MID)
# the source in the work RAM's banks: copied in and out at first
svbk(2); copy16(R_T1 + PN, 0xD100, PN)
for _ in range(2): dma(0, 0xD100, P, PN)
check('from the work RAM\'s bank 2', MID)
svbk(1); copy16(W_T, 0xD100, PN)
for _ in range(3): dma(0, 0xD100, P, PN)
check('the same address in bank 1, three times', MID)
svbk(2); dma(0, 0xD100, P, PN); check('bank 2 again', MID)
svbk(1); dma(0, 0xD100, P, PN); check('bank 1 again', MID)
# ... and mapped: a frame that changes the bank a dozen times
for _ in range(6): svbk(2); svbk(1)
frames(2)
for _ in range(3): dma(0, 0xD100, P, PN)
check('mapped: bank 1, three times', MID)
svbk(2)
for _ in range(2): dma(0, 0xD100, P, PN)
check('mapped: bank 2', MID)
svbk(3); copy16(W_T, 0xD100, PN)
for _ in range(3): dma(0, 0xD100, P, PN)
x = rd(0xD103); poke(0xD103, x ^ 0x20); dma(0, 0xD100, P, PN); check('mapped: bank 3, its source changes', MID)
svbk(1)
for _ in range(2): dma(0, 0xD100, P, PN)
check('mapped: bank 1', MID)
svbk(2); copy16(R_A2 + PN, 0xD400, PN)
for _ in range(3): dma(1, 0xD400, P, PN)
check('mapped: attributes from bank 2', MID)
svbk(1); copy16(W_A, 0xD400, PN)
for _ in range(3): dma(1, 0xD400, P, PN)
check('mapped: attributes from bank 1', MID)
svbk(2); dma(1, 0xD400, P, PN); check('mapped: bank 2 again', MID)
svbk(1); dma(1, 0xD400, P, PN); dma(1, 0xD400, P, PN); check('mapped: bank 1 again', MID)
both(R_T0, R_A0, 3); check('the end: both maps', FULL)

# ---- the end: the results against what they must be, the screen's colour
n2 = 2 * len(expect)
e(0x21, EXP & 0xFF, EXP >> 8, 0x11, RES & 0xFF, RES >> 8, 0x01, n2 & 0xFF, n2 >> 8)
e(0x1A, 0xBE, 0x20, 0x0E)                               # l: ld a, (de) / cp (hl) / jr nz, bad
e(0x23, 0x13, 0x0B, 0x78, 0xB1, 0x20, 0xF5)             # inc hl / inc de / dec bc / ld a, b / or c / jr nz, l
e(0x3E, 0xA5, 0x01, 0xE0, 0x03, 0x18, 0x0F)             # ld a, A5 / ld bc, 03E0 (green) / jr col
e(0x7B, 0xEA, (FLAG + 1) & 0xFF, (FLAG + 1) >> 8)       # bad: where
e(0x7A, 0xEA, (FLAG + 2) & 0xFF, (FLAG + 2) >> 8)
e(0x3E, 0x5A, 0x01, 0x1F, 0x00)                         # ld a, 5A / ld bc, 001F (red)
e(0x00, 0x00)
e(0xEA, FLAG & 0xFF, FLAG >> 8)                         # col: ld (FLAG), a
e(0x3E, 0x80, 0xE0, 0x68, 0x16, 0x20)                   # BCPS = 80h (from the first, going on) / ld d, 32
e(0x79, 0xE0, 0x69, 0x78, 0xE0, 0x69, 0x15, 0x20, 0xF7) # ld a, c / BCPD / ld a, b / BCPD / dec d / jr nz
e(0x76, 0x00, 0x18, 0xFC)                               # halt / nop / jr

def build():
    assert 0x150 + len(code) <= EXP, len(code)
    rom[0x40] = 0xD9                                    # the vertical blank: reti
    c = [0x11, 0x00, 0x00, 0x2A, 0x83, 0x5F, 0x7A, 0xCE, 0x00, 0x07, 0x57, 0x0B, 0x78, 0xB1, 0x20, 0xF3, 0xC9]
    rom[CKS:CKS + len(c)] = bytes(c)                    # DE = the checksum of BC bytes from HL
    rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])
    rom[0x134:0x143] = b'DMATEST'.ljust(15, b'\0')
    rom[0x143] = 0x80; rom[0x147] = 0; rom[0x148] = 0; rom[0x149] = 0
    rom[0x14D] = (-sum(rom[0x134:0x14D]) - 25) & 0xFF   # the header's checksum
    rom[0x150:0x150 + len(code)] = bytes(code)
    for i, (_, _, v) in enumerate(expect):
        rom[EXP + 2 * i] = v & 0xFF; rom[EXP + 2 * i + 1] = v >> 8
    return rom

if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--check':
        w = open(sys.argv[2], 'rb').read()              # (the work RAM, C000h up: gbrun.py's GBRUN_DUMPW)
        bad = [(i, n, b, v, w[2 * i] | w[2 * i + 1] << 8) for i, (n, b, v) in enumerate(expect) if (w[2 * i] | w[2 * i + 1] << 8) != v]
        flag = w[FLAG - 0xC000]
        print('%d checksums, %d wrong; the program says %s' % (len(expect), len(bad),
              {0xA5: 'all the same', 0x5A: 'wrong from %04Xh' % (w[FLAG - 0xC000 + 1] | w[FLAG - 0xC000 + 2] << 8)}.get(flag, 'nothing (%02Xh): not at its end' % flag)))
        for i, n, b, v, g in bad[:20]:
            print('  %3d %s, bank %d: %04X, must be %04X' % (i, n, b, g, v))
        sys.exit(1 if bad or flag != 0xA5 else 0)
    if len(sys.argv) != 2: sys.exit(__doc__)
    open(sys.argv[1], 'wb').write(build())
    print('%s: %d bytes of code, %d checksums' % (sys.argv[1], len(code), len(expect)))
