#!/usr/bin/env python3
"""A tiny test ROM for the loop that sends two bytes a turn to the VDP with a
wait after each (drc.c, patch 549: Ayrton Senna's Super Monaco GP II writes
its name table with it):
    OUTI / PUSH BC / POP BC / OUTI / PUSH BC / POP BC / JP NZ,back
translated as OTIR is. With the display off (the picture is not what is
looked at: the VDP's memory and the work RAM are), every frame, after the
frame interrupt and a wait that takes it past the frame's end, it sends 40
bytes to the name table, 256 (B = 0) to it again, 64 to the tiles, 32 to
the palette, 66 more, then with the interrupts off 2, 16 to the sprite
table, 32 that end in the two bytes under the stack, where the PUSH BCs
write, 34 through the work RAM's mirror that start two bytes before them,
66 whose first 64 reach them (these three go the slow way, an instruction
at a time) and 64 that end one byte before them. After each it
stores BC, HL and the flags, and after the last four the word left under
the stack. The turns are cut by the lines' cycles.
  python3 mkoutiptest.py outip.gg && python3 drcsys.py ./libdrcsys.so outip.gg 60 /tmp/outip "" 0 --check
(the same ROM for libdrcsys_sms.so)"""
import sys
code = bytearray()
def b(*x): code.extend(x)
def w(v): return (v & 0xFF, (v >> 8) & 0xFF)
b(0xF3, 0xED, 0x56, 0x31, *w(0xDFF0), 0xC3, *w(0x0100))        # DI ; IM 1 ; LD SP,DFF0 ; JP 0100
code.extend(b'\x00' * (0x38 - len(code)))
b(0xF5, 0xDB, 0xBF, 0xF1, 0xFB, 0xED, 0x4D)                    # PUSH AF ; IN A,(BF) ; POP AF ; EI ; RETI
code.extend(b'\x00' * (0x100 - len(code)))
# the VDP's registers: display off, the frame interrupt on
for r, v in ((0, 0x06), (1, 0xA0), (2, 0xFF), (5, 0xFF), (6, 0xFB), (10, 0xFF)):
    b(0x3E, v, 0xD3, 0xBF, 0x3E, 0x80 | r, 0xD3, 0xBF)
# a pattern in the work RAM: C000h-C0FFh = 00h-FFh, and at its end (DFE0h-DFFFh is the stack's)
b(0x21, *w(0xC000), 0xAF)                                      # LD HL,C000 ; XOR A
b(0x77, 0x23, 0x3C, 0x20, 0xFB)                                # LD (HL),A ; INC HL ; INC A ; JR NZ
out = [0xC100]
def send(addr, hl, n, tag, di=0):
    """the VDP's address (tag 40h: VRAM write, C0h: the palette), then the loop with B = n; di: with the
    interrupts off, and the word under the stack stored after it"""
    b(0xF3)                                                    # DI
    b(0x3E, addr & 0xFF, 0xD3, 0xBF, 0x3E, ((addr >> 8) & 0x3F) | tag, 0xD3, 0xBF)
    if not di: b(0xFB)                                         # EI
    b(0x21, *w(hl), 0x06, n & 0xFF, 0x0E, 0xBE)                # LD HL,hl ; LD B,n ; LD C,BE
    back = len(code)
    b(0xED, 0xA3, 0xC5, 0xC1, 0xED, 0xA3, 0xC5, 0xC1, 0xC2, *w(back))
    a = out[0]
    b(0xED, 0x43, *w(a), 0x22, *w(a + 2), 0xF5, 0xD1, 0xED, 0x53, *w(a + 4))   # LD (a),BC ; LD (a+2),HL ; PUSH AF ; POP DE ; LD (a+4),DE
    out[0] += 6
    if di:
        a = out[0]
        b(0xED, 0x73, *w(a), 0x2A, *w(a), 0x2B, 0x56, 0x2B, 0x5E, 0xED, 0x53, *w(a))   # LD (a),SP ; LD HL,(a) ; DEC HL ; LD D,(HL) ; DEC HL ; LD E,(HL) ; LD (a),DE
        out[0] += 2
        b(0xFB)                                                # EI
loop = len(code)
out[0] = 0xC100
b(0xFB, 0x76)                                                  # EI ; HALT: the frame interrupt, line 192
b(0x01, *w(800), 0x0B, 0x78, 0xB1, 0x20, 0xFB)                 # LD BC,800 ; DEC BC ; LD A,B ; OR C ; JR NZ: 91 lines
send(0x3800 + 6 * 64, 0xC000, 40, 0x40)      # a row of the name table
send(0x3800 + 10 * 64, 0xC000, 0, 0x40)      # 256 bytes: four rows of it
send(0x0400, 0xC020, 64, 0x40)               # two tiles
send(0x0000, 0xC040, 32, 0xC0)               # the palette
send(0x3800 + 20 * 64 + 8, 0xC0F0, 2, 0x40, 1)   # one turn
send(0x3F00, 0xC000, 16, 0x40, 1)            # the sprite table
send(0x3800 + 22 * 64, 0xDFD0, 32, 0x40, 1)  # up to DFEFh: the last two are the word the PUSH BCs write (SP is DFF0h)
send(0x3800 + 24 * 64, 0xFFCE, 34, 0x40, 1)  # the same through the mirror, from two bytes before
send(0x0C00, 0xDFAF, 66, 0x40, 1)            # 64 bytes from here reach the first of the two: the slow way
send(0x0E00, 0xDFAE, 64, 0x40, 1)            # and from here end one before it: a turn of 64
send(0x0800, 0xC080, 66, 0x40)               # three turns of 32 and more
b(0x2A, *w(0xC1F0), 0x23, 0x22, *w(0xC1F0))                    # a counter of the frames
b(0xC3, *w(loop))                                              # JP loop
open(sys.argv[1], 'wb').write(bytes(code) + b'\x00' * (0x8000 - len(code)))
print(len(code), "bytes of code")
