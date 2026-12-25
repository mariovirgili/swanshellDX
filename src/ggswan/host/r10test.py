#!/usr/bin/env python3
"""A Game Gear test cartridge for the VDP's register 10 (the line
counter's reload) written with a new value again and again: by the line
interrupt's handler at every interrupt, by the main code after waits of
many lengths, and now and then twice with the line interrupt turned off
(register 0, bit 4) and on again after it.

usage: r10test.py out.gg
       drcsys.py libdrcsys.so out.gg 600 prefix "" 0 --flags-left \\
                 --ref-lib other/libdrcsys.so --same-code

The handler keeps the V counter of every line interrupt in a page of the
work RAM (C100h-C1FFh, round and round), so where the interrupts fall
shows there. Translated code stores register 10 in the control port's
routine when the line interrupt is on (drc.c, patch 536) where C used to
plan the timing again: a build from before that patch must have the same
RAM, frame after frame. Against the interpreter the frames are not
the same (a line interrupt is taken where a block ends, the main code's
waits shift).

The main code does not write the register in the frame's last 16 lines
(V counter F0h and above). The counter is reloaded on every line below
the picture and the lines are started many at a time, with the register
as it is then: a write during the last line, or in the cycles the last
block runs past the frame's end, is taken for the next frame's first
reload too, where the VDP has the value of that line's start. The two
builds then take different values (one starts the lines at the write,
the other at the frame's end) and neither is the VDP's.
"""
import sys

code = bytearray(0x8000)
def put(at, *b):
    code[at:at + len(b)] = bytes(b)
    return at + len(b)
def w(v): return [v & 255, v >> 8]

LOGP, SEED, FRAMES, FLAG, SEED2 = 0xC000, 0xC002, 0xC003, 0xC004, 0xC005
START, VBL = 0x0100, 0x0080
def reg(val, r): return [0x3E, val, 0xD3, 0xBF, 0x3E, 0x80 | r, 0xD3, 0xBF]   # LD A,val / OUT (BFh),A / LD A,80h+r / OUT (BFh),A

put(0x0000, 0xF3, 0xED, 0x56, 0x31, 0xF0, 0xDF, 0xC3, *w(START))    # DI / IM 1 / LD SP,DFF0h / JP start
put(0x0066, 0xED, 0x45)                                              # the pause button: RETN

# the interrupt: the frame's (the status' bit 7), or a line's
at = put(0x0038, 0x08, 0xD9, 0xDB, 0xBF, 0xB7, 0xFA, *w(VBL))        # EX AF,AF' / EXX / IN A,(BFh) / OR A / JP M,vbl
at = put(at, 0xDB, 0x7E, 0x2A, *w(LOGP), 0x77, 0x2C, 0x22, *w(LOGP)) # IN A,(7Eh) / LD HL,(logp) / LD (HL),A / INC L / LD (logp),HL
at = put(at, 0x3A, *w(SEED), 0x47, 0x87, 0x87, 0x80, 0x3C, 0x32, *w(SEED))   # seed = seed * 5 + 1
at = put(at, 0xE6, 0x0F, 0xD3, 0xBF, 0x3E, 0x8A, 0xD3, 0xBF)         # AND 0Fh / OUT (BFh),A / LD A,8Ah / OUT (BFh),A
at = put(at, 0xD9, 0x08, 0xFB, 0xC9)                                 # EXX / EX AF,AF' / EI / RET
assert at <= 0x0066
at = put(VBL, 0x21, *w(FRAMES), 0x34, 0x3E, 0x01, 0x32, *w(FLAG))    # LD HL,frames / INC (HL) / LD A,1 / LD (flag),A
at = put(at, 0xD9, 0x08, 0xFB, 0xC9)

at = put(START, 0x21, 0x00, 0xC1, 0x22, *w(LOGP))                    # LD HL,C100h / LD (logp),HL
at = put(at, 0x3E, 0x01, 0x32, *w(SEED), 0x3E, 0x07, 0x32, *w(SEED2))
at = put(at, 0xAF, 0x32, *w(FRAMES), 0x32, *w(FLAG))
at = put(at, *reg(0x16, 0), *reg(0xE0, 1), *reg(0x05, 10), 0xFB)     # the line and frame interrupts on, a line in six; EI
main = at
at = put(at, 0x3A, *w(SEED2), 0x47, 0x87, 0x87, 0x80, 0xC6, 0x07, 0x32, *w(SEED2))   # seed2 = seed2 * 5 + 7
at = put(at, 0x47, 0x10, 0xFE)                                       # LD B,A / DJNZ $
at = put(at, 0xDB, 0x7E, 0xFE, 0xF0, 0x30, 15)                       # IN A,(7Eh) / CP F0h / JR NC,skip
at = put(at, 0x3A, *w(SEED2), 0x0F, 0x0F, 0xE6, 0x1F)                # LD A,(seed2) / RRCA / RRCA / AND 1Fh
at = put(at, 0xF3, 0xD3, 0xBF, 0x3E, 0x8A, 0xD3, 0xBF, 0xFB)         # DI / OUT (BFh),A / LD A,8Ah / OUT (BFh),A / EI
skip = at
assert code[skip - 16] == 15 and code[skip - 17] == 0x30
at = put(at, 0x3A, *w(SEED2), 0xE6, 0xE0, 0xC2, *w(main))            # LD A,(seed2) / AND E0h / JP NZ,main
at = put(at, 0xF3, *reg(0x06, 0), 0xFB, 0x06, 0x80, 0x10, 0xFE)      # the line interrupt off; LD B,80h / DJNZ $
at = put(at, 0xF3, *reg(0x03, 10), 0xFB, 0x06, 0x60, 0x10, 0xFE)     # register 10 = 3; a wait
at = put(at, 0xF3, *reg(0x09, 10), *reg(0x16, 0), 0xFB)              # register 10 = 9; the line interrupt on
at = put(at, 0xC3, *w(main))

open(sys.argv[1], 'wb').write(code)
print("%s: 32 KiB, the code to %04Xh" % (sys.argv[1], at))
