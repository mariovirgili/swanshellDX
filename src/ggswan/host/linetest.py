#!/usr/bin/env python3
"""A Game Gear test cartridge for the line routine of translated code (the
LINE stub, ws/drc_rt.c put_line): the start of a line interrupt's line
reached in every state the routine tells apart.

usage: linetest.py out.gg
       drcsys.py libdrcsys.so out.gg 3000 prefix "" 0 --flags-left \\
                 --ref-lib other/libdrcsys.so --same-code

The line interrupt is on, one line in six at the start (register 10 = 5).
Its handler (IM 1, 0038h) keeps the V counter of every interrupt in a page
of the work RAM (C100h-C1FFh, round and round) and counts them; the frame
interrupt counts the frames. The main code makes the next 16-bit seed
(seed * 5 + 3619h, then the V counter added to its low byte: the run does
not repeat, and a V counter read wrong changes all that follows), waits
as many DJNZ turns as the low byte, then does one of sixteen things drawn
from the low byte's bits 2-5 (C is the low byte, B the turns left: 0,
DE twice the thing's number), and again. "A wait" below is as many turns
as the seed's high byte:

  0-3   nothing
  4     DI, a wait, twelve PUSH HL / POP HL and EI: lines that start with
        the interrupts off, and an EI with an interrupt waiting at the end
        of a block of 256 cycles (the cycles run out there now and then)
  5     HALT
  6     IM 2 (I = 03h, the vector at 03FFh) for a wait, then IM 1 again:
        its handler counts apart
  7     register 10 = 0..15
  8     register 10 = 80h..9Fh for a wait, then 0..15 (128 lines and more
        to the next interrupt: from 144 lines on, more cycles than a run
        holds)
  9     SP = C004h, PUSH BC and PUSH DE (SP = C000h: the interrupt's PC
        goes below the work RAM, to the cartridge RAM turned on at the
        start), a wait, the two POPs, SP back; SP + BC + DE as they are
        after the POPs kept in RAM and added to the seed
  10    SP = C003h and PUSH BC (SP = C001h: the PC at BFFFh and C000h), a
        wait, the POP, SP back; SP + BC kept and added to the seed
  11    a routine in RAM (C200h) that changes its own LD B,n and waits
        that many turns
  12    ROM bank 1 in slot 0 for a wait (the two banks hold the same
        bytes: the block at 0038h has another key), then bank 0 again
  13    the line interrupt off (register 0 = 06h) for a wait of 60 lines
        and more, then on
  14    a long wait: LD B,0 / DJNZ $ three times (3,323 cycles each, 14
        lines and more in one block)
  15    register 10 = 0 (an interrupt on every line) for a wait

Register 10 is not written in the frame's last 16 lines (V counter F0h and
above), as in r10test.py. A build with another LINE routine must have the
same RAM, video RAM and screen, frame after frame (--ref-lib ... --same-code).

Not so the interpreter, nor the same build without links (--ref-drc): an
interrupt is taken where a block ends and the cycles have run out, and
without links the blocks end in more places. The seed and the log follow
(3,000 frames: one V counter of the log a line apart for nine frames),
and so does the video RAM's end: translated code keeps the stack in the
work RAM with no check, so the handler's PUSH AF with SP = C000h (the
interrupt taken at SP = C002h, after the first POP of thing 9) goes to
the two bytes below the work RAM in the WonderSwan's memory, the video
RAM's 3FFEh-3FFFh, where the interpreter writes the cartridge RAM.
"""
import sys

code = bytearray(0x4000)
labels = {}
fix = []      # (position, label, kind)
at = [0]
def org(a): at[0] = a
def lab(name): labels[name] = at[0]
def b(*v):
    for x in v:
        code[at[0]] = x & 255; at[0] += 1
def ww(name_or_val):
    if isinstance(name_or_val, str):
        fix.append((at[0], name_or_val, 'w')); b(0, 0)
    else:
        b(name_or_val & 255, name_or_val >> 8)
def jr(op, name):
    b(op); fix.append((at[0], name, 'r')); b(0)

LOGP, CNT, FRAMES, SEED, SAVESP, POPPED, IM2CNT = 0xC010, 0xC012, 0xC013, 0xC014, 0xC016, 0xC018, 0xC01A
RAMR = 0xC200
def reg_a(r): b(0xD3, 0xBF, 0x3E, 0x80 | r, 0xD3, 0xBF)   # OUT (BFh),A / LD A,80h+r / OUT (BFh),A
def reg(val, r): b(0x3E, val); reg_a(r)                    # LD A,val / ...
def wait(n): b(0x06, n, 0x10, 0xFE)                        # LD B,n / DJNZ $

org(0x0000)
b(0xF3, 0xED, 0x56, 0x31, 0xF0, 0xDF, 0xC3); ww('start')   # DI / IM 1 / LD SP,DFF0h / JP start

# the interrupt, IM 1: the frame's (the status' bit 7), or a line's
org(0x0038)
b(0xF5, 0xDB, 0xBF, 0xB7, 0xFA); ww('vbl')                 # PUSH AF / IN A,(BFh) / OR A / JP M,vbl
b(0xE5, 0xDB, 0x7E, 0x2A); ww(LOGP)                        # PUSH HL / IN A,(7Eh) / LD HL,(logp)
b(0x77, 0x2C, 0x22); ww(LOGP)                              # LD (HL),A / INC L / LD (logp),HL
b(0x21); ww(CNT); b(0x34, 0xE1, 0xF1, 0xFB, 0xC9)          # LD HL,cnt / INC (HL) / POP HL / POP AF / EI / RET
assert at[0] <= 0x0066
org(0x0066)
b(0xED, 0x45)                                              # the pause button: RETN
lab('vbl')
b(0xE5, 0x21); ww(FRAMES); b(0x34, 0xE1, 0xF1, 0xFB, 0xC9) # PUSH HL / LD HL,frames / INC (HL) / POP HL / POP AF / EI / RET
# the interrupt, IM 2
lab('im2')
b(0xF5, 0xDB, 0xBF, 0xE5, 0x21); ww(IM2CNT)                # PUSH AF / IN A,(BFh) / PUSH HL / LD HL,im2cnt
b(0x34, 0xE1, 0xF1, 0xFB, 0xED, 0x4D)                      # INC (HL) / POP HL / POP AF / EI / RETI
# the routine for the work RAM: its LD B,n goes on by 7 at every call
lab('ramsrc')
b(0x3A); ww(RAMR + 9); b(0xC6, 0x07, 0x32); ww(RAMR + 9)   # LD A,(n) / ADD A,7 / LD (n),A
b(0x06, 0x20, 0x10, 0xFE, 0xC9)                            # LD B,n / DJNZ $ / RET
lab('ramend')
assert at[0] <= 0x00F0

org(0x0100)
lab('start')
b(0x3E, 0x08, 0x32); ww(0xFFFC)                            # LD A,08h / LD (FFFCh),A: cartridge RAM at 8000h
b(0x21, 0x00, 0xC1, 0x22); ww(LOGP)                        # LD HL,C100h / LD (logp),HL
b(0xAF, 0x32); ww(CNT); b(0x32); ww(FRAMES); b(0x32); ww(IM2CNT)
b(0x21, 0x07, 0x00, 0x22); ww(SEED)                        # LD HL,0007h / LD (seed),HL
b(0x21); ww('ramsrc'); b(0x11); ww(RAMR); b(0x01); ww(labels['ramend'] - labels['ramsrc']); b(0xED, 0xB0)   # LDIR
b(0x3E, 0x03, 0xED, 0x47)                                  # LD A,03h / LD I,A
reg(0x16, 0); reg(0xE0, 1); reg(0x05, 10)                  # the line and frame interrupts on, a line in six
b(0xFB)                                                    # EI
lab('main')
b(0x2A); ww(SEED); b(0x54, 0x5D, 0x29, 0x29, 0x19)         # LD HL,(seed) / LD D,H / LD E,L / ADD HL,HL x 2 / ADD HL,DE
b(0x11); ww(0x3619); b(0x19)                               # LD DE,3619h / ADD HL,DE
b(0xDB, 0x7E, 0x85, 0x6F, 0x22); ww(SEED)                  # IN A,(7Eh) / ADD A,L / LD L,A / LD (seed),HL
b(0x4F, 0x47, 0x10, 0xFE)                                  # LD C,A / LD B,A / DJNZ $
b(0x79, 0x0F, 0x0F, 0xE6, 0x0F)                            # LD A,C / RRCA / RRCA / AND 0Fh
b(0x87, 0x5F, 0x16, 0x00, 0x21); ww('table')               # ADD A,A / LD E,A / LD D,0 / LD HL,table
b(0x19, 0x7E, 0x23, 0x66, 0x6F, 0xE9)                      # ADD HL,DE / LD A,(HL) / INC HL / LD H,(HL) / LD L,A / JP (HL)
lab('table')
for k in range(16):
    ww('act%d' % k if k >= 4 else 'main')

def back(): b(0xC3); ww('main')
def seed_wait():                                           # a wait: the seed's high byte, in turns
    b(0x3A); ww(SEED + 1); b(0x47, 0x10, 0xFE)
def r10_ok(skip):                                          # IN A,(7Eh) / CP F0h / JR NC,skip
    b(0xDB, 0x7E, 0xFE, 0xF0); jr(0x30, skip)

lab('act4')
b(0xF3); seed_wait(); wait(0x40)                           # DI / waits
for k in range(12): b(0xE5, 0xE1)                          # PUSH HL / POP HL x 12: 252 cycles in the EI's block
b(0xFB); back()                                            # EI
lab('act5')
b(0x76); back()                                            # HALT
lab('act6')
b(0xED, 0x5E); seed_wait(); wait(0x00); b(0xED, 0x56); back()   # IM 2 / waits / IM 1
lab('act7')
r10_ok('a7x')
b(0x3A); ww(SEED + 1); b(0xE6, 0x0F, 0xF3); reg_a(10); b(0xFB)
lab('a7x'); back()
lab('act8')
r10_ok('a8x')
b(0x3A); ww(SEED + 1); b(0xE6, 0x1F, 0xF6, 0x80, 0xF3); reg_a(10); b(0xFB)
seed_wait()
r10_ok('a8x')
b(0x3A); ww(SEED); b(0xE6, 0x0F, 0xF3); reg_a(10); b(0xFB)
lab('a8x'); back()
lab('act9')
b(0xED, 0x73); ww(SAVESP); b(0x31); ww(0xC004)             # LD (savesp),SP / LD SP,C004h
b(0xC5, 0xD5); seed_wait(); b(0xD1, 0xC1)                  # PUSH BC / PUSH DE / wait / POP DE / POP BC
b(0x21, 0x00, 0x00, 0x39, 0x09, 0x19)                      # LD HL,0 / ADD HL,SP / ADD HL,BC / ADD HL,DE
jr(0x18, 'mix')                                            # JR mix
lab('act10')
b(0xED, 0x73); ww(SAVESP); b(0x31); ww(0xC003)             # LD (savesp),SP / LD SP,C003h
b(0xC5); seed_wait(); b(0xC1)                              # PUSH BC / wait / POP BC
b(0x21, 0x00, 0x00, 0x39, 0x09)                            # LD HL,0 / ADD HL,SP / ADD HL,BC
lab('mix')
b(0xED, 0x7B); ww(SAVESP); b(0x22); ww(POPPED)             # LD SP,(savesp) / LD (popped),HL
b(0xEB, 0x2A); ww(SEED); b(0x19, 0x22); ww(SEED); back()   # EX DE,HL / LD HL,(seed) / ADD HL,DE / LD (seed),HL
lab('act11')
b(0xCD); ww(RAMR); back()                                  # CALL C200h
lab('act12')
b(0x3E, 0x01, 0x32); ww(0xFFFD); seed_wait(); wait(0x00)   # LD A,1 / LD (FFFDh),A / waits
b(0xAF, 0x32); ww(0xFFFD); back()                          # XOR A / LD (FFFDh),A
lab('act13')
b(0xF3); reg(0x06, 0); b(0xFB); seed_wait()
b(0x06, 0x00, 0x10, 0xFE, 0x10, 0xFE, 0x10, 0xFE, 0x10, 0xFE)   # LD B,0 / DJNZ $ x 4
b(0xF3); reg(0x16, 0); b(0xFB); back()
lab('act14')
b(0x06, 0x00, 0x10, 0xFE, 0x10, 0xFE, 0x10, 0xFE); back()  # LD B,0 / DJNZ $ x 3
lab('act15')
r10_ok('a15x')
b(0xAF, 0xF3); reg_a(10); b(0xFB); seed_wait(); wait(0x00)
r10_ok('a15x')
b(0x3E, 0x05, 0xF3); reg_a(10); b(0xFB)
lab('a15x'); back()
end = at[0]
assert end <= 0x03F0

# IM 2's vector: (I << 8) | FFh = 03FFh
code[0x03FF] = labels['im2'] & 255; code[0x0400] = labels['im2'] >> 8

for pos, name, kind in fix:
    v = labels[name]
    if kind == 'w':
        code[pos] = v & 255; code[pos + 1] = v >> 8
    else:
        d = v - (pos + 1)
        assert -128 <= d <= 127, name
        code[pos] = d & 255

# two banks with the same bytes (slot 0 with either: the same code)
open(sys.argv[1], 'wb').write(bytes(code) + bytes(code))
print("%s: 32 KiB, the code to %04Xh" % (sys.argv[1], end))
