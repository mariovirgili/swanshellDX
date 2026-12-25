#!/usr/bin/env python3
"""A Game Boy test ROM for the STAT interrupt's routine when it does
nothing (patch 540: gb_drc.c m0h_walk and hw_find, gb_drc_asm.s m0h_try). The
interrupt is asked for at every line's end (STAT bit 3); the routine at
0048h is one of seven, by the first argument:
  1  G-ZERO's shape: PUSH AF, LDH A, (44h), CP 8Fh / JR Z, CP 30h / JR NC,
     CP 60h / JR C: nothing below line 30h and from 60h, a count by line
     (C300h + LY) between, a count at line 8Fh
  2  AND 03h / JP NZ: work on every fourth line
  3  NOP, SUB 20h / JR C, SUB 40h / JR NC, SUB C0h, OR A / JR Z, AND A /
     JP Z, JR: work at line 20h only
  4  PUSH AF, POP AF, RETI at 0048h itself: nothing on any line
  5  LY stored at every line: never nothing
  6  nothing below line 10h; from there a second read of LY, stored
  7  RETI alone (no AF under the stack: left to the blocks)
The program: the vertical blank's interrupt counts frames (C0F1h) and
logs TIMA and DIV by frame (C100h, C200h: a cycle more or less in any
interrupt moves them); then
  frames 0-19     G-ZERO's wait, HALT / NOP / LDH A, (91h) / OR A / JR Z
  frames 20-59    a loop of short blocks that end with other flags each
                  (ADD, SUB, AND, CP: what PUSH AF leaves under the stack)
  frames 60-89    the same with the timer's interrupt on (4096 a second)
  frames 90-109   the stack in the high RAM (SP = FFFEh)
  frames 110-129  SP = C004h (the lowest the two pushes fit in the work
                  RAM), then 130-139 SP = C003h (they do not)
  frames 140-149  the LCD off, the interrupt asked for by writing IF; then
                  STAT's, the timer's, the serial port's and the keys'
                  asked for together 64 times, then the last two, then
                  the last (their counts at C0F8h and C0F9h: 41h, 42h)
  frames 150 on   the wait again
Two builds are compared by the state's hashes at every frame (the work
RAM has the bytes under the stack, the logs and the counts):
  mkgbm0test.py 1 m0test1.gb
  GBRUN_GBTIME=1 GBRUN_FHASH=a.fh gbrun.py old.elf m0test1.gb 200 a
  GBRUN_GBTIME=1 GBRUN_FHASH=b.fh gbrun.py new.elf m0test1.gb 200 b
SPDX-License-Identifier: GPL-3.0-or-later"""
import sys

variant = int(sys.argv[1])
rom = bytearray([0xFF]) * 0x8000
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])      # nop; jp 0150h
rom[0x134:0x13C] = b'M0TEST%d ' % variant
rom[0x147] = 0; rom[0x148] = 0; rom[0x149] = 0          # (no mapper, 32 KiB, no RAM)

class Asm:
    def __init__(self, org):
        self.org = org; self.code = bytearray(); self.labels = {}; self.rel = []; self.abs = []
    def here(self): return self.org + len(self.code)
    def e(self, *b): self.code.extend(b)
    def lab(self, n): self.labels[n] = self.here()
    def jr(self, op, n): self.e(op, 0); self.rel.append((len(self.code) - 1, n))
    def jp(self, op, n): self.e(op, 0, 0); self.abs.append((len(self.code) - 2, n))
    def put(self):
        for at, n in self.rel:
            d = self.labels[n] - (self.org + at + 1)
            assert -128 <= d <= 127, n
            self.code[at] = d & 0xFF
        for at, n in self.abs:
            a = self.labels[n]
            self.code[at] = a & 0xFF; self.code[at + 1] = a >> 8
        rom[self.org:self.org + len(self.code)] = self.code

# the vertical blank's routine (0040h -> 0180h)
v = Asm(0x180)
v.e(0xF5, 0xE5)                         # push af; push hl
v.e(0x21, 0xF1, 0xC0, 0x34)             # ld hl, C0F1h; inc (hl)
v.e(0x6E, 0x26, 0xC1)                   # ld l, (hl); ld h, C1h
v.e(0xF0, 0x05, 0x77)                   # ldh a, (05h); ld (hl), a
v.e(0x24, 0xF0, 0x04, 0x77)             # inc h; ldh a, (04h); ld (hl), a
v.e(0x3E, 0x01, 0xE0, 0x91)             # ld a, 1; ldh (91h), a
v.e(0xE1, 0xF1, 0xD9)                   # pop hl; pop af; reti
v.put()
rom[0x40:0x43] = bytes([0xC3, 0x80, 0x01])
# the timer's (0050h -> 01C0h): its count at C0F7h
t = Asm(0x1C0)
t.e(0xF5, 0xFA, 0xF7, 0xC0, 0x3C, 0xEA, 0xF7, 0xC0, 0xF1, 0xD9)    # push af; ld a, (C0F7h); inc a; ld (C0F7h), a; pop af; reti
t.put()
rom[0x50:0x53] = bytes([0xC3, 0xC0, 0x01])
# the serial port's (0058h -> 01D0h) and the keys' (0060h -> 01E0h): their counts at C0F8h and C0F9h
for vec, at, cnt in ((0x58, 0x1D0, 0xF8), (0x60, 0x1E0, 0xF9)):
    rom[at:at + 10] = bytes([0xF5, 0xFA, cnt, 0xC0, 0x3C, 0xEA, cnt, 0xC0, 0xF1, 0xD9])
    rom[vec:vec + 3] = bytes([0xC3, at & 0xFF, at >> 8])

# the STAT interrupt's routine
s = Asm(0x200)
RET = (0xF1, 0xD9)                      # pop af; reti
def count_at(a): s.e(0xFA, a & 0xFF, a >> 8, 0x3C, 0xEA, a & 0xFF, a >> 8)     # ld a, (a); inc a; ld (a), a
if variant == 1:
    s.e(0xF5, 0xF0, 0x44)               # push af; ldh a, (44h)
    s.e(0xFE, 0x8F); s.jr(0x28, 'l8f')  # cp 8Fh; jr z
    s.e(0xFE, 0x30); s.jr(0x30, 'la')   # cp 30h; jr nc
    s.e(*RET)
    s.lab('la')
    s.e(0xFE, 0x60); s.jr(0x38, 'lw')   # cp 60h; jr c
    s.e(*RET)
    s.lab('lw')
    s.e(0xE5, 0x26, 0xC3, 0x6F, 0x34, 0xE1)     # push hl; ld h, C3h; ld l, a; inc (hl); pop hl
    s.e(*RET)
    s.lab('l8f')
    count_at(0xC0F4)
    s.e(*RET)
elif variant == 2:
    s.e(0xF5, 0xF0, 0x44)
    s.e(0xE6, 0x03); s.jp(0xC2, 'ret')  # and 03h; jp nz
    count_at(0xC0F5)
    s.lab('ret')
    s.e(*RET)
elif variant == 3:
    s.e(0xF5, 0x00, 0xF0, 0x44)         # push af; nop; ldh a, (44h)
    s.e(0xD6, 0x20); s.jr(0x38, 'ret')  # sub 20h; jr c
    s.e(0xD6, 0x40); s.jr(0x30, 'ret')  # sub 40h; jr nc
    s.e(0xD6, 0xC0)                     # sub C0h: A = LY - 20h
    s.e(0xB7); s.jr(0x28, 'lw')         # or a; jr z: line 20h
    s.e(0xA7); s.jp(0xCA, 'lw')         # and a; jp z (never)
    s.jr(0x18, 'ret')
    s.lab('lw')
    count_at(0xC0F5)
    s.lab('ret')
    s.e(*RET)
elif variant == 5:
    s.e(0xF5, 0xF0, 0x44, 0xEA, 0xF6, 0xC0)     # push af; ldh a, (44h); ld (C0F6h), a
    s.e(*RET)
elif variant == 6:
    s.e(0xF5, 0xF0, 0x44)
    s.e(0xFE, 0x10); s.jr(0x30, 'l2')   # cp 10h; jr nc
    s.e(*RET)
    s.lab('l2')
    s.e(0xF0, 0x44, 0xEA, 0xF6, 0xC0)   # ldh a, (44h); ld (C0F6h), a
    s.e(*RET)
if variant == 4: rom[0x48:0x4B] = bytes([0xF5, 0xF1, 0xD9])
elif variant == 7: rom[0x48] = 0xD9
else:
    s.put()
    rom[0x48:0x4B] = bytes([0xC3, 0x00, 0x02])

m = Asm(0x300)
rom[0x150:0x153] = bytes([0xC3, 0x00, 0x03])
e = m.e
def frame_below(n, back, far=False):
    e(0xFA, 0xF1, 0xC0, 0xFE, n)        # ld a, (C0F1h); cp n
    if far: m.jp(0xDA, back)            # jp c
    else: m.jr(0x38, back)              # jr c
def wait_loop(tag, n):
    m.lab(tag + 'p')
    e(0xAF, 0xE0, 0x91)                 # xor a; ldh (91h), a
    m.lab(tag + 'w')
    e(0x76, 0x00, 0xF0, 0x91, 0xB7)     # halt; nop; ldh a, (91h); or a
    m.jr(0x28, tag + 'w')               # jr z
    if n: frame_below(n, tag + 'p')
    else: m.jr(0x18, tag + 'p')
def busy_loop(tag, n):
    m.lab(tag)
    e(0x03, 0x79, 0x80)                 # inc bc; ld a, c; add a, b
    m.jr(0x30, tag + '1'); e(0x14)      # jr nc; inc d
    m.lab(tag + '1')
    e(0x78, 0x91)                       # ld a, b; sub c
    m.jr(0x28, tag + '2'); e(0x5F)      # jr z; ld e, a
    m.lab(tag + '2')
    e(0x79, 0xE6, 0x0F)                 # ld a, c; and 0Fh
    m.jr(0x20, tag + '3'); e(0x1C)      # jr nz; inc e
    m.lab(tag + '3')
    e(0x79, 0xFE, 0x80)                 # ld a, c; cp 80h
    m.jp(0xDA, tag + '4'); e(0x1D)      # jp c; dec e
    m.lab(tag + '4')
    frame_below(n, tag, far=True)

e(0xF3, 0x31, 0xF0, 0xDF)               # di; ld sp, DFF0h
e(0x21, 0x00, 0xC0, 0x01, 0x00, 0x04)   # ld hl, C000h; ld bc, 0400h
m.lab('clr')
e(0xAF, 0x22, 0x0B, 0x78, 0xB1)         # xor a; ld (hl+), a; dec bc; ld a, b; or c
m.jr(0x20, 'clr')
e(0xAF, 0xE0, 0x91)                     # xor a; ldh (91h), a
e(0x3E, 0x91, 0xE0, 0x40)               # ld a, 91h; ldh (40h), a: the LCD on
e(0x3E, 0x08, 0xE0, 0x41)               # ld a, 08h; ldh (41h), a: the interrupt at each line's end
e(0x3E, 0x05, 0xE0, 0x07)               # ld a, 5; ldh (07h), a: the timer, 16 cycles a count
e(0xAF, 0xE0, 0x06, 0xE0, 0x05, 0xE0, 0x04, 0xE0, 0x0F)     # xor a; TMA, TIMA, DIV, IF
e(0x3E, 0x03, 0xE0, 0xFF)               # ld a, 03h; ldh (FFh), a
e(0x01, 0x00, 0x00, 0x11, 0x00, 0x00)   # ld bc, 0; ld de, 0
e(0xFB)                                 # ei
wait_loop('a', 20)
busy_loop('b', 60)
e(0x3E, 0x07, 0xE0, 0xFF)               # the timer's interrupt too
busy_loop('c', 90)
e(0x3E, 0x03, 0xE0, 0xFF)
e(0x31, 0xFE, 0xFF)                     # ld sp, FFFEh
busy_loop('d', 110)
e(0x31, 0x04, 0xC0)                     # ld sp, C004h
busy_loop('f', 130)
e(0x31, 0x03, 0xC0)                     # ld sp, C003h
busy_loop('g', 140)
e(0x31, 0xF0, 0xDF)                     # ld sp, DFF0h
# the LCD off (in the vertical blank: after the wait), the interrupt by IF
e(0xAF, 0xE0, 0x91)
m.lab('hw')
e(0x76, 0x00, 0xF0, 0x91, 0xB7)
m.jr(0x28, 'hw')
e(0x3E, 0x11, 0xE0, 0x40)               # ld a, 11h; ldh (40h), a: off
e(0x21, 0x00, 0x04)                     # ld hl, 0400h
m.lab('off')
e(0x3E, 0x02, 0xE0, 0x0F)               # ld a, 02h; ldh (0Fh), a
e(0x00, 0x00, 0x2B, 0x7C, 0xB5)         # nop; nop; dec hl; ld a, h; or l
m.jr(0x20, 'off')
# four of them asked for at once through IF, the LCD off still: taken in
# their order, STAT's, the timer's, the serial port's, the keys' (patch
# 542: the vector is found another way); then the last two, then the last
e(0x3E, 0x1F, 0xE0, 0xFF)               # ld a, 1Fh; ldh (FFh), a
e(0x21, 0x40, 0x00)                     # ld hl, 0040h
m.lab('all')
e(0x3E, 0x1E, 0xE0, 0x0F)               # ld a, 1Eh; ldh (0Fh), a
e(0x00, 0x00, 0x2B, 0x7C, 0xB5)         # nop; nop; dec hl; ld a, h; or l
m.jr(0x20, 'all')
e(0x3E, 0x18, 0xE0, 0x0F, 0x00, 0x00)   # ld a, 18h; ldh (0Fh), a; nop; nop
e(0x3E, 0x10, 0xE0, 0x0F, 0x00, 0x00)   # ld a, 10h; ldh (0Fh), a; nop; nop
e(0x3E, 0x03, 0xE0, 0xFF)               # ld a, 03h; ldh (FFh), a
e(0x3E, 0x91, 0xE0, 0x40)               # on again
e(0x78, 0xEA, 0xE0, 0xC0, 0x79, 0xEA, 0xE1, 0xC0)   # B, C, D, E to C0E0h
e(0x7A, 0xEA, 0xE2, 0xC0, 0x7B, 0xEA, 0xE3, 0xC0)
wait_loop('z', 0)
m.put()
assert m.here() < 0x4000

# the header's checksum
x = 0
for a in range(0x134, 0x14D): x = (x - rom[a] - 1) & 0xFF
rom[0x14D] = x
open(sys.argv[2], 'wb').write(rom)
