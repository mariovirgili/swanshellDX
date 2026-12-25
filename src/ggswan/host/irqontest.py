#!/usr/bin/env python3
"""A Game Gear test cartridge: the line interrupt turned on with the frame
under way, the counter reaching 0 some lines later.

usage: irqontest.py out.gg
       drcsys.py libdrcsys.so out.gg 300 prefix "" 0 --flags-left

Every frame, from its frame interrupt: the line interrupt off (register 0
= 06h), register 10 = 65 (the counter is reloaded with it on the lines
below the picture, so it reaches 0 at line 65 of the next frame), a wait
for line 2 of the next frame on the V counter, then HL = 0, the line
interrupt on (register 0 = 16h), EI and a loop that only counts:

    loop: INC HL / JP loop          (16 cycles a turn)

The line interrupt's handler keeps H in C100h and the V counter in C101h
and turns the line interrupt off again. From line 2 to line 65 the loop
makes some 890 turns: H = 03h at line 41h.

When the frame began, the stop planned was the frame presented, line 168
(no line interrupt then). Up to patch 533 the cycles given for it stayed
given when the plan changed to an earlier stop: the loop ran on to line
168 and the interrupt came there, the frame's position put back on line
65 for it: C100h = 09h (some 2,360 turns), C101h = 41h. drcsys.py compares
with the interpreter, which stops at every line: the RAM differs in every
frame from the second. From patch 534 it is the same.
"""
import sys

code = bytearray(0x8000)
def put(at, *b):
    code[at:at + len(b)] = bytes(b)
    return at + len(b)
def w(v): return [v & 255, v >> 8]
def reg(val, r): return [0x3E, val, 0xD3, 0xBF, 0x3E, 0x80 | r, 0xD3, 0xBF]   # LD A,val / OUT (BFh),A / LD A,80h+r / OUT (BFh),A

FRAMES, COUNT, LINE = 0xC000, 0xC100, 0xC101
START, FRAME = 0x0100, 0x0080

put(0x0000, 0xF3, 0xED, 0x56, 0x31, 0xF0, 0xDF, 0xC3, *w(START))    # DI / IM 1 / LD SP,DFF0h / JP start
put(0x0066, 0xED, 0x45)                                              # the pause button: RETN

# the interrupt: the frame's (the status' bit 7), or the line's
at = put(0x0038, 0xDB, 0xBF, 0xB7, 0xFA, *w(FRAME))                  # IN A,(BFh) / OR A / JP M,frame
at = put(at, 0x7C, 0x32, *w(COUNT))                                  # LD A,H / LD (count),A
at = put(at, 0xDB, 0x7E, 0x32, *w(LINE))                             # IN A,(7Eh) / LD (line),A
at = put(at, *reg(0x06, 0), 0xFB, 0xC9)                              # the line interrupt off / EI / RET
assert at <= 0x0066

# the frame interrupt: the frame's work from the start, the stack too
at = put(FRAME, 0x31, 0xF0, 0xDF, 0x21, *w(FRAMES), 0x34)            # LD SP,DFF0h / LD HL,frames / INC (HL)
at = put(at, *reg(0x06, 0), *reg(65, 10))                            # the line interrupt off; register 10 = 65
wait = at
at = put(at, 0xDB, 0x7E, 0xFE, 0x02, 0x20, 0xFA)                     # IN A,(7Eh) / CP 02h / JR NZ,wait
assert code[at - 1] == (wait - at) & 255
at = put(at, 0x21, 0x00, 0x00, *reg(0x16, 0), 0xFB)                  # LD HL,0 / the line interrupt on / EI
loop = at
at = put(at, 0x23, 0xC3, *w(loop))                                   # INC HL / JP loop

at = put(START, 0xAF, 0x32, *w(FRAMES), 0x32, *w(COUNT), 0x32, *w(LINE))   # XOR A / LD (frames),A / ...
at = put(at, *reg(0x06, 0), *reg(0xE0, 1), 0xFB)                     # the frame interrupt on; EI
at = put(at, 0x18, 0xFE)                                             # JR $ (until the first frame interrupt)

open(sys.argv[1], 'wb').write(code)
print("%s: 32 KiB" % sys.argv[1])
