#!/usr/bin/env python3
"""A ColecoVision test cartridge for IN r,(C) with C not known when the
block is made (drc.c, patch 531): cvswan reads the controllers' ports,
E0h-FFh, in the block then, and leaves any other port to the interpreter.

usage: cvintest.py out.col
       drcsys.py libdrcsys_cv.so out.col 700 prefix KEYS 0
       (KEYS, the joystick and the keypad at some frames, for instance
        "40:01,70:-,100:K5,130:-,160:0A,200:40,230:K#,260:-,300:05,340:K0")

Every frame the cartridge sets one mode (joystick, OUT (C0h); keypad,
OUT (80h)) and one port of FCh, FFh, E0h, DFh, E2h, FDh, E3h, C1h - 16
frames for all of them - and with them runs IN B, C, D, E, H, L and A,(C),
each with the carry clear and with it set, the IN after LD C,n / JR +0:
first in its block, C unknown. After each IN the eight registers (F
without bits 3 and 5, which translated code leaves at 0) are added into
two sums at 7300h and 7301h, and kept at 7320h; the frame's number is at
7310h. Then it waits for the frame's interrupt. drcsys.py compares the
work RAM with the interpreter's every frame: a wrong byte, flag or
register shows there.
"""
import sys

ORG = 0x8000
code = bytearray()
def emit(*b): code.extend(b)
def here(): return ORG + len(code)
def w(v): return [v & 255, v >> 8]

SUMS, LAST, FRAME, FLAG = 0x7300, 0x7320, 0x7310, 0x7311
PORTS = [0xFC, 0xFF, 0xE0, 0xDF, 0xE2, 0xFD, 0xE3, 0xC1]

# the cartridge's header: no title screen, the start, the restarts, the NMI
emit(0x55, 0xAA, *[0] * 8)
start_at = len(code); emit(0, 0)
for _ in range(6): emit(0xC9, 0, 0)          # RST 08h-30h: RET
emit(0xED, 0x4D, 0)                          # the maskable interrupt: RETI
nmi_at = len(code); emit(0xC3, 0, 0)         # the NMI: JP nmi
while len(code) < 0x30: emit(0)

# the sums: the 8 bytes above the return address
sum_at = here()
emit(0x21, 0x02, 0x00, 0x39)                 # LD HL,2 / ADD HL,SP
emit(0xE5)                                   # PUSH HL
emit(0x11, *w(LAST), 0x01, 0x08, 0x00, 0xED, 0xB0)   # LD DE,LAST / LD BC,8 / LDIR
emit(0xE1)                                   # POP HL
emit(0x06, 0x08, 0xED, 0x5B, *w(SUMS))       # LD B,8 / LD DE,(SUMS)
emit(0x7B, 0x86, 0x07, 0x5F, 0x82, 0x57, 0x23, 0x10, 0xF7)   # LD A,E / ADD A,(HL) / RLCA / LD E,A / ADD A,D / LD D,A / INC HL / DJNZ
emit(0xED, 0x53, *w(SUMS), 0xC9)             # LD (SUMS),DE / RET

nmi = here()
emit(0xDB, 0xBF, 0x3E, 0x01, 0x32, *w(FLAG), 0xED, 0x45)   # IN A,(BFh) / LD A,1 / LD (FLAG),A / RETN

start = here()
emit(0x31, 0xB0, 0x73)                       # LD SP,73B0h
emit(0xAF, 0x32, *w(SUMS), 0x32, *w(SUMS + 1), 0x32, *w(FRAME), 0x32, *w(FLAG))
emit(0x3E, 0xE0, 0xD3, 0xBF, 0x3E, 0x81, 0xD3, 0xBF)   # the VDP's register 1: the frame interrupt on
main = here()
emit(0x3A, *w(FRAME), 0xE6, 0x0F, 0x87)      # LD A,(FRAME) / AND 0Fh / ADD A,A
emit(0x5F, 0x16, 0x00, 0x21)                 # LD E,A / LD D,0 / LD HL,table
table_ref = len(code); emit(0, 0)
emit(0x19, 0x7E, 0x23, 0x66, 0x6F, 0xE9)     # ADD HL,DE / LD A,(HL) / INC HL / LD H,(HL) / LD L,A / JP (HL)
table = here()
code[table_ref:table_ref + 2] = bytes(w(table))
table_at = len(code); emit(*[0] * 32)

done_refs = []
for k in range(16):
    code[table_at + 2 * k:table_at + 2 * k + 2] = bytes(w(here()))
    mode, port = (0xC0, 0x80)[k & 1], PORTS[k >> 1]
    emit(0xD3, mode)                         # OUT (mode),A
    for r in (0, 1, 2, 3, 4, 5, 7):          # B C D E H L A
        for carry in (0, 1):
            emit(0x0E, port, 0x18, 0x00)     # LD C,port / JR +0
            emit(0x37 if carry else 0xB7)    # SCF / OR A
            emit(0xED, 0x40 | r << 3)        # IN r,(C)
            emit(0xF5, 0xE3, 0x7D, 0xE6, 0xD7, 0x6F, 0xE3)   # PUSH AF / EX (SP),HL / LD A,L / AND D7h / LD L,A / EX (SP),HL
            emit(0xC5, 0xD5, 0xE5)           # PUSH BC / PUSH DE / PUSH HL
            emit(0xCD, *w(sum_at))           # CALL sum
            emit(0xE1, 0xD1, 0xC1, 0xF1)     # POP HL / POP DE / POP BC / POP AF
    emit(0xC3); done_refs.append(len(code)); emit(0, 0)   # JP done
done = here()
for at in done_refs: code[at:at + 2] = bytes(w(done))
emit(0x21, *w(FRAME), 0x34)                  # LD HL,FRAME / INC (HL)
wait = here()
emit(0x3A, *w(FLAG), 0xB7, 0x28, 0xFA)       # LD A,(FLAG) / OR A / JR Z,wait
emit(0xAF, 0x32, *w(FLAG), 0xC3, *w(main))   # XOR A / LD (FLAG),A / JP main

code[start_at:start_at + 2] = bytes(w(start))
code[nmi_at + 1:nmi_at + 3] = bytes(w(nmi))
assert len(code) <= 0x4000
used = len(code)
code.extend(b'\xFF' * (0x4000 - len(code)))
open(sys.argv[1], 'wb').write(code)
print("%s: %d bytes used, 16 frames a round, 14 IN r,(C) a frame" % (sys.argv[1], used))
