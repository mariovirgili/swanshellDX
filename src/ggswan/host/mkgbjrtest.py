#!/usr/bin/env python3
"""A Game Boy test ROM for JR to the next instruction (18h 00h), a delay of
12 cycles that no longer ends a block (patch 539: gb_asm.s scf_jr,
gb_drc.c scan_block and translate_block). Each test leaves bytes in the
work RAM from C000h:
  1  the flags kept across one and across rows of them (Z, C, H, N)
  2  the cycles: the timer (16 cycles a count, DIV cleared first) after a
     loop of five in a row, DEC B, JP NZ - Retroid's delay - with B = 1,
     2, 7 and 51, and after its outer loop (DEC DE / LD A, E / OR D /
     RET Z / LD B, 51) with DE = 3
  3  a row entered at its third one (a CALL into it)
  4  one as a block's last instruction and as the next block's first
     (a block is cut when its instructions' cycles, and two for each,
     reach 90: LD C, 0 and 29 INC C)
  5  one after EI with an interrupt asked for: where the handler was
     called from (the address after it) and how many times
  6  the same row and loop copied to the work RAM (C800h) and run there
     (a block in RAM keeps the old way)
  7  one before a conditional jump taken and one not taken, and JR NZ
     back over a row
  8  the outer loop with DE = 40 (2.3 frames) with the vertical blank's
     interrupt on, started at one (HALT): the interrupts counted (3) and
     the timer after it - the cycles are the same wherever in the loop
     an interrupt is taken
Two builds are compared by the work RAM's first 256 bytes (the stack's
end keeps the address test 8's last interrupt found the program at,
DFF9h: it is not the same instruction in a build that ends a block at
each JR and in one that does not):
  mkgbjrtest.py jrtest.gb
  GBRUN_GBTIME=1 GBRUN_DUMPW=a.bin gbrun.py old.elf jrtest.gb 120
  GBRUN_GBTIME=1 GBRUN_DUMPW=b.bin gbrun.py new.elf jrtest.gb 120
and the timer's bytes by hand: a turn of the loop is 80 cycles, 5 counts.
Right, gbswan and gbcswan, patches 538 and 539, from C000h:
  80 80 01 0F 20 40 00 90 | 06 0B 24 00 0D | C0 09 11 | 1E 1E | 02 |
  D0 35 | 22 00 05 10 | 81 03 | A5; C080h: 8B 04 95 04; C0F0h: 02 03
SPDX-License-Identifier: GPL-3.0-or-later"""
import sys

rom = bytearray([0xFF]) * 0x8000
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])      # nop; jp 0150h
rom[0x134:0x13C] = b'JRTEST  '
rom[0x147] = 0; rom[0x148] = 0; rom[0x149] = 0          # (no mapper, 32 KiB, no RAM)
code = bytearray()
ORG = 0x150
labels, fix = {}, []
def here(): return ORG + len(code)
def e(*b): code.extend(b)
def lab(n): labels[n] = here()
def w16(n): fix.append((len(code), n)); e(0, 0)         # a label's address
JR0 = (0x18, 0x00)
def row(n):
    for _ in range(n): e(*JR0)
def store_a(): e(0x22)                                  # ld (hl+), a
def store_f(): e(0xF5, 0xC1, 0x79, 0x22)                # push af; pop bc; ld a, c; ld (hl+), a
def timer_start():
    # TAC = 5 (on, 16 cycles a count), DIV cleared, TIMA = 0
    e(0x3E, 0x05, 0xE0, 0x07)                           # ld a, 5; ldh (07h), a
    e(0xAF, 0xE0, 0x04, 0xE0, 0x05)                     # xor a; ldh (04h), a; ldh (05h), a
def timer_read(): e(0xF0, 0x05, 0x22)                   # ldh a, (05h); ld (hl+), a

# the interrupt's handler (timer, 0050h): the address it was called from
# to (DE), DE moved on, the count at C0F0h one more
h = bytearray([
    0xF5, 0xE5,                 # push af; push hl
    0xF8, 0x04,                 # ld hl, sp + 4
    0x2A, 0x12, 0x13,           # ld a, (hl+); ld (de), a; inc de
    0x7E, 0x12, 0x13,           # ld a, (hl); ld (de), a; inc de
    0x21, 0xF0, 0xC0, 0x34,     # ld hl, C0F0h; inc (hl)
    0xE1, 0xF1, 0xD9,           # pop hl; pop af; reti
])
rom[0x50:0x50 + 3] = bytes([0xC3, 0x00, 0x02])          # jp 0200h
rom[0x200:0x200 + len(h)] = h
# the vertical blank's (0040h): its count at C0F1h one more
v = bytes([0xF5, 0xFA, 0xF1, 0xC0, 0x3C, 0xEA, 0xF1, 0xC0, 0xF1, 0xD9])   # push af; ld a, (C0F1h); inc a; ld (C0F1h), a; pop af; reti
rom[0x40:0x43] = bytes([0xC3, 0x20, 0x02])              # jp 0220h
rom[0x220:0x220 + len(v)] = v
ORG = 0x300
rom[0x150:0x153] = bytes([0xC3, 0x00, 0x03])            # jp 0300h

e(0xF3)                                                 # di
e(0x31, 0xFF, 0xDF)                                     # ld sp, DFFFh
e(0xAF, 0xE0, 0x0F, 0xE0, 0xFF)                         # xor a; ldh (0Fh), a; ldh (FFh), a
e(0x21, 0x00, 0xC0)                                     # ld hl, C000h
e(0x11, 0x80, 0xC0)                                     # ld de, C080h (test 5's bytes)
e(0xAF, 0xEA, 0xF0, 0xC0)                               # xor a; ld (C0F0h), a

# 1: the flags across
e(0xAF); row(1); store_f()                              # xor a: Z
e(0xAF); row(5); store_f()
e(0x37); row(1); e(0x3E, 0x00, 0xCE, 0x00); store_a()   # scf; ld a, 0; adc a, 0 -> 1
e(0x37); row(3); e(0x3E, 0x10, 0xDE, 0x00); store_a()   # scf; ld a, 10h; sbc a, 0 -> 0Fh
e(0x3E, 0x0F, 0x3C); row(2); store_f()                  # ld a, 0Fh; inc a: H
e(0x3E, 0x05, 0xFE, 0x03); row(4); store_f()            # ld a, 5; cp 3: N
e(0x3E, 0x99, 0xC6, 0x01); row(1); e(0x27); store_a(); store_f()   # ld a, 99h; add a, 1; daa -> 00h, Z C

# 2: the cycles
for n in (1, 2, 7, 51):
    timer_start()
    e(0x06, n)                                          # ld b, n
    lab('loop%d' % n)
    row(5)
    e(0x05, 0xC2); w16('loop%d' % n)                    # dec b; jp nz, loop
    timer_read()
timer_start()
e(0xD5, 0x11, 0x03, 0x00)                               # push de; ld de, 3
e(0xCD); w16('delay')                                   # call delay
e(0xD1)                                                 # pop de
timer_read()
e(0xC3); w16('t3')
lab('delay')
e(0x1B, 0x7B, 0xB2, 0xC8, 0x06, 0x33)                   # dec de; ld a, e; or d; ret z; ld b, 51
lab('dloop')
row(5)
e(0x05, 0xC2); w16('dloop')                             # dec b; jp nz, dloop
e(0x00); row(1)                                         # nop; jr +0 (as Retroid's goes on)
e(0xC3); w16('delay')                                   # jp delay

# 3: a row entered at its third one
lab('t3')
timer_start()
e(0x3E, 0x07, 0xFE, 0x07)                               # ld a, 7; cp 7: Z, N
e(0xCD); w16('mid')                                     # call mid
store_f()
timer_read()
e(0xCD); w16('rowrt')                                   # (and from its start, after)
timer_read()
e(0xC3); w16('t4')
lab('rowrt')
row(2)
lab('mid')
row(3)
e(0xC9)                                                 # ret

# 4: as a block's last instruction and as the next block's first
lab('t4')
e(0xC3); w16('t4a')                                     # (a jump: the block starts at t4a)
lab('t4a')
e(0x0E, 0x00)                                           # ld c, 0
for _ in range(28): e(0x0C)                             # inc c x 28
row(1)                                                  # the block's last
e(0x0C, 0x0C)
e(0x79); store_a()                                      # ld a, c -> 30
e(0xC3); w16('t4b')
lab('t4b')
e(0x0E, 0x00)
for _ in range(29): e(0x0C)                             # inc c x 29
row(1)                                                  # the next block's first
e(0x0C)
e(0x79); store_a()                                      # -> 30

# 5: after EI, an interrupt asked for
e(0x3E, 0x00, 0xE0, 0x07)                               # ld a, 0; ldh (07h), a (the timer off)
e(0x3E, 0x04, 0xE0, 0xFF, 0xE0, 0x0F)                   # ld a, 4; ldh (FFh), a; ldh (0Fh), a
e(0xFB); row(1)                                         # ei; jr +0
lab('after_ei')
e(0x00, 0x00, 0xF3)                                     # nop; nop; di
e(0x3E, 0x04, 0xE0, 0x0F)                               # ld a, 4; ldh (0Fh), a
e(0xFB); row(3)                                         # ei; jr +0 x 3
e(0x00, 0xF3)                                           # nop; di
e(0xAF, 0xE0, 0xFF, 0xE0, 0x0F)                         # xor a; ldh (FFh), a; ldh (0Fh), a
e(0xFA, 0xF0, 0xC0); store_a()                          # ld a, (C0F0h) -> 2

# 6: in the work RAM
e(0xE5)                                                 # push hl
e(0x21); w16('ramsrc')                                  # ld hl, ramsrc
e(0x01, 0x00, 0xC8)                                     # ld bc, C800h
e(0x16, 0x20)                                           # ld d, 32
lab('cp')
e(0x2A, 0x02, 0x03, 0x15, 0x20, 0xFA)                   # ld a, (hl+); ld (bc), a; inc bc; dec d; jr nz, cp
e(0xE1)                                                 # pop hl
e(0x11, 0x90, 0xC0)                                     # ld de, C090h (as it was, for the handler)
timer_start()
e(0x06, 0x09)                                           # ld b, 9
e(0x37)                                                 # scf
e(0xCD, 0x00, 0xC8)                                     # call C800h
store_f()
timer_read()
e(0xC3); w16('t7')
lab('ramsrc')
ram = bytearray()
ram += bytes(JR0 * 5) + bytes([0x05, 0xC2, 0x00, 0xC8])  # row of five; dec b; jp nz, C800h
ram += bytes(JR0 * 2) + bytes([0xC9])                    # jr +0 x 2; ret
assert len(ram) <= 32
code.extend(ram + bytes(32 - len(ram)))

# 7: before conditional jumps, and JR NZ back over a row
lab('t7')
e(0x3E, 0x01, 0xB7); row(1)                             # ld a, 1; or a: NZ
e(0x28, 0x02)                                           # jr z, +2 (not taken)
e(0x3E, 0x22)                                           # ld a, 22h
store_a()
e(0xAF); row(2)                                         # xor a: Z
e(0x28, 0x02)                                           # jr z, +2 (taken)
e(0x3E, 0x33)                                           # ld a, 33h (left out)
store_a()                                               # -> 0
timer_start()
e(0x06, 0x05, 0x0E, 0x00)                               # ld b, 5; ld c, 0
lab('back')
row(2)
e(0x0C, 0x05, 0x20, 0xF8)                               # inc c; dec b; jr nz, back
e(0x79); store_a()                                      # -> 5
timer_read()

# 8: the long delay with the vertical blank's interrupt on
e(0x3E, 0x91, 0xE0, 0x40)                               # ld a, 91h; ldh (40h), a (the screen on)
e(0xAF, 0xEA, 0xF1, 0xC0, 0xE0, 0x0F)                   # xor a; ld (C0F1h), a; ldh (0Fh), a
e(0x3E, 0x01, 0xE0, 0xFF)                               # ld a, 1; ldh (FFh), a
e(0xFB, 0x76, 0x00)                                     # ei; halt; nop
timer_start()
e(0xD5, 0x11, 40, 0x00)                                 # push de; ld de, 40
e(0xCD); w16('delay')                                   # call delay
e(0xD1, 0xF3)                                           # pop de; di
timer_read()
e(0xFA, 0xF1, 0xC0); store_a()                          # ld a, (C0F1h) -> 3
e(0xAF, 0xE0, 0xFF)                                     # xor a; ldh (FFh), a
e(0x3E, 0xA5); store_a()                                # the end's mark
lab('end')
e(0x18, 0xFE)                                           # jr end

for at, n in fix:
    a = labels[n]
    code[at] = a & 0xFF; code[at + 1] = a >> 8
assert 0x300 + len(code) < 0x4000
rom[0x300:0x300 + len(code)] = code
# (the header's checksum, for an emulator that looks)
x = 0
for i in range(0x134, 0x14D): x = (x - rom[i] - 1) & 0xFF
rom[0x14D] = x
open(sys.argv[1], 'wb').write(rom)
print('after EI: %04Xh' % labels['after_ei'])
