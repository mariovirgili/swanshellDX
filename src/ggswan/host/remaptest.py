#!/usr/bin/env python3
"""A Game Gear test cartridge for what a block does after the timing is to
be planned again (z80_break: here the VDP's register 10 written with a
new value while the line interrupt is off) and before its next exit.

usage: remaptest.py out.gg
       drcsys.py libdrcsys.so out.gg 300 prefix "" 0 --flags-left --ref-drc

The frame interrupt's handler writes register 10 - a new value one frame
in four: with the same value the block's exit is an ordinary one and gets
linked - and then, with no jump in between, waits with LD B,0 / DJNZ $ (256
turns, 3,323 cycles, which translated code takes at once: OutRun's handler
does this at 03EDh); then, as OutRun, it waits for a line of the next
frame (20h) reading the V counter, and keeps the number of its reads in
C100h-C101h. The main code counts in C010h-C011h until the next interrupt.

Up to patch 532 the block counted down from -30000 after such a write, the
wait took the 16-bit count past -32768, and the block's exits stayed
linked for another 32,767 cycles with no line started in them: the V
counter stood still past the frame's end. --ref-drc runs the same build
with no links, where every exit comes back to C: the two must have the
same RAM in every frame (patch 533).
"""
import sys

code = bytearray(0x8000)
def put(at, *b):
    code[at:at + len(b)] = bytes(b)
    return at + len(b)
def w(v): return [v & 255, v >> 8]

COUNT, MAIN, VLOG = 0xC000, 0xC010, 0xC100
START = 0x0400
def reg(val, r): return [0x3E, val, 0xD3, 0xBF, 0x3E, 0x80 | r, 0xD3, 0xBF]

put(0x0000, 0xF3, 0xED, 0x56, 0x31, 0xF0, 0xDF, 0xC3, *w(START))    # DI / IM 1 / LD SP,DFF0h / JP start
put(0x0066, 0xED, 0x45)                                              # the pause button: RETN
at = put(0x0038, 0xC3, *w(0x0080))                                   # the interrupt: JP handler
at = put(0x0080, 0x08, 0xD9, 0xDB, 0xBF)                             # EX AF,AF' / EXX / IN A,(BFh)
at = put(at, 0x21, *w(COUNT), 0x34, 0x7E)                            # LD HL,count / INC (HL) / LD A,(HL)
at = put(at, 0x0F, 0x0F, 0xE6, 0x3F)                                 # RRCA / RRCA / AND 3Fh: a new value a frame in four
at = put(at, 0xD3, 0xBF, 0x3E, 0x8A, 0xD3, 0xBF)                     # OUT (BFh),A / LD A,8Ah / OUT (BFh),A: register 10
at = put(at, 0x06, 0x00, 0x10, 0xFE)                                 # LD B,0 / DJNZ $
at = put(at, 0x21, 0x00, 0x00)                                       # LD HL,0
at = put(at, 0x23, 0xDB, 0x7E, 0xFE, 0x20, 0x20, 0xF9)               # INC HL / IN A,(7Eh) / CP 20h / JR NZ,-7
at = put(at, 0x22, *w(VLOG))                                         # LD (vlog),HL
at = put(at, 0xD9, 0x08, 0xFB, 0xC9)                                 # EXX / EX AF,AF' / EI / RET
assert at <= START

at = put(START, 0x21, *w(COUNT), 0x36, 0x10)                         # LD HL,count / LD (HL),10h
at = put(at, 0x21, 0x00, 0x00, 0x22, *w(MAIN))                       # LD HL,0 / LD (main),HL
at = put(at, *reg(0x06, 0), *reg(0xE0, 1), *reg(0xFF, 10), 0xFB)     # no line interrupt, the frame's on; EI
main = at
at = put(at, 0x2A, *w(MAIN), 0x23, 0x22, *w(MAIN), 0xC3, *w(main))   # LD HL,(main) / INC HL / LD (main),HL / JP main

open(sys.argv[1], 'wb').write(code)
print("%s: 32 KiB, the handler to %04Xh" % (sys.argv[1], START))
