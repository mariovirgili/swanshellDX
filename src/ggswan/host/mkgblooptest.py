#!/usr/bin/env python3
"""Makes a Game Boy test ROM for the copying and filling loops done by one
routine call (gb_drc_asm.s, s_copy0-5, s_fill0-2; patch 392: also for code
in RAM, and the forms with C for the count): seven loops, in ROM and
copied to the work RAM (DE00h), each run with counts 1, 2, 5, 40 and 0
(256) or, for the 16 bit ones, 1, 2, 300, from and to the ROM, the work
RAM, the patterns, the maps, the high RAM, the echo and across the end of the work RAM.
After each: A, F, B, C, D, E, H, L at D000h up. Two builds are compared by
the work RAM (GBRUN_DUMPW) and by gbrun.py's checksums:
  mkgblooptest.py looptest.gb
  GBRUN_GBTIME=1 GBRUN_DUMPW=a.bin gbrun.py old.elf looptest.gb 60
SPDX-License-Identifier: GPL-3.0-or-later"""
import sys
rom = bytearray([0xFF]) * 0x8000
def put(a, b):
    rom[a:a + len(b)] = bytes(b); return a + len(b)
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])
rom[0x134:0x13E] = b'LOOPTEST  '
rom[0x147] = 0; rom[0x148] = 0; rom[0x149] = 0
# (name, bytes, count register: b, c, d or bc, kind)
loops = [
    ('copy hl->de dec b', [0x2A, 0x12, 0x13, 0x05, 0x20, 0xFA, 0xC9], 'b', 'hd'),
    ('copy hl->de dec c', [0x2A, 0x12, 0x13, 0x0D, 0x20, 0xFA, 0xC9], 'c', 'hd'),
    ('copy hl->de dec bc b|c', [0x2A, 0x12, 0x13, 0x0B, 0x78, 0xB1, 0x20, 0xF8, 0xC9], 'bc', 'hd'),
    ('copy hl->de dec bc c|b', [0x2A, 0x12, 0x13, 0x0B, 0x79, 0xB0, 0x20, 0xF8, 0xC9], 'bc', 'hd'),
    ('fill dec b', [0x22, 0x05, 0x20, 0xFC, 0xC9], 'b', 'f'),
    ('fill dec c', [0x22, 0x0D, 0x20, 0xFC, 0xC9], 'c', 'f'),
    ('fill dec d', [0x22, 0x15, 0x20, 0xFC, 0xC9], 'd', 'f'),
]
LIB, RAMLIB = 0x7000, 0xDE00
off = []
a = LIB
for _, b, _, _ in loops:
    off.append(a - LIB); a = put(a, b)
liblen = a - LIB
for i in range(0x100): rom[i] = (i * 7 + 3) & 0xFF            # (the first area: no interrupts are on)
for i in range(0x200): rom[0x7200 + i] = (i * 11 + 9) & 0xFF
pairs = [(0x0000, 0xC100), (0x7200, 0xC300), (0xC100, 0xC500), (0xC100, 0x8010), (0xC100, 0x9810), (0xC100, 0xFF90),
         (0xC600, 0xC601), (0xC601, 0xC600), (0x3FF0, 0xC800), (0xC100, 0xDF00), (0xE100, 0xCA00), (0x9810, 0xCB00)]
fills = [0xC100, 0x8020, 0x9820, 0xFF90, 0xDCF0, 0xE200, 0xA000]
c = []
def e(*b): c.extend(b)
e(0xF3, 0x31, 0xFE, 0xDD)                              # di / ld sp, DDFE: below the loops in RAM
e(0x21, 0x00, 0xC0)
e(0x7D, 0x84, 0x22, 0x7C, 0xFE, 0xD0, 0x20, 0xF8)      # the work RAM C000h-CFFFh: a count
e(0x21, LIB & 0xFF, LIB >> 8, 0x11, RAMLIB & 0xFF, RAMLIB >> 8, 0x06, liblen)
e(0x1A, 0x00)                                          # (not one of the loops: ld a,(de) / nop)
e(0x2A, 0x12, 0x13, 0x05, 0x20, 0xF8)
res = 0xD000
n = 0
for base in (LIB, RAMLIB):
    for k, (_, _, reg, kind) in enumerate(loops):
        counts = [1, 2, 300] if reg == 'bc' else [1, 2, 5, 40, 0]
        for (src, dst) in (pairs if kind == 'hd' else [(0, f) for f in fills]):
            for cnt in counts:
                if kind == 'hd': e(0x21, src & 0xFF, src >> 8, 0x11, dst & 0xFF, dst >> 8)
                else: e(0x21, dst & 0xFF, dst >> 8, 0x11, 0x34, 0x12)
                if reg == 'bc': e(0x01, cnt & 0xFF, cnt >> 8)
                elif reg == 'b': e(0x01, 0x77, cnt)
                elif reg == 'c': e(0x01, cnt, 0x77)
                else: e(0x01, 0x55, 0x66, 0x16, cnt)
                e(0x3E, (cnt * 17 + k) & 0xFF, 0xB7 if n & 1 else 0x37)
                t = base + off[k]
                e(0xCD, t & 0xFF, t >> 8)
                # the registers summed into two bytes (room: 2 a run)
                e(0xF5, 0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0xEA, res & 0xFF, res >> 8)     # push af / a += b..l / ld (res), a
                e(0xF1, 0xF5, 0xC1, 0x79, 0xEA, (res + 1) & 0xFF, (res + 1) >> 8)           # pop af / push af / pop bc / ld a, c (F) / ld (res + 1), a
                res += 2; n += 1
assert res <= 0xDCF0, hex(res)
e(0x18, 0xFE)
assert 0x150 + len(c) <= 0x7000, hex(0x150 + len(c))
put(0x150, c)
open(sys.argv[1], 'wb').write(rom)
print(n, 'runs; code to %04Xh, results to %04Xh' % (0x150 + len(c), res))
