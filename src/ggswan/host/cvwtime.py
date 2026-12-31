#!/usr/bin/env python3
"""cvwtime.py: what cvswan's native WRITER (ws/cv_hle.inc, patch 597) takes
from the built-in BIOS's bytes (core/cv_bios.h): the T-states of each
straight run of WRITER's loop, put_obj, the sprites' code and put_cx - the
numbers cv_hle.inc and ws/drc_asm.s add up - and the three sums
ws/drc_rt.c cv_writer_find looks for. Run it again when core/cv_bios.asm
changes any of that code: the sums will no longer match (the native loop
then turns itself off), and the numbers and addresses must follow.

A conditional jump or return inside a run counts as not taken; what it
takes more when taken is listed after it."""
import os, re, sys
HERE = os.path.dirname(os.path.abspath(__file__))
s = open(os.path.join(HERE, '..', 'core', 'cv_bios.h')).read()
M = bytes(int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{2})', s[s.index('{', s.index('cv_bios_builtin')):]))[:0x2000]
assert len(M) == 0x2000

def one(pc):
    """(length, T not taken, T taken or None)"""
    op = M[pc]
    if op in (0xDD, 0xFD):
        o2 = M[pc + 1]
        if o2 == 0xE5: return 2, 15, None                   # push ix
        if o2 == 0xE1: return 2, 14, None                   # pop ix
        if o2 == 0x23: return 2, 10, None                   # inc ix
        if o2 == 0x21: return 4, 14, None                   # ld ix, nn
        if (o2 & 0xC7) == 0x46 and o2 != 0x76: return 3, 19, None   # ld r, (ix+d)
        if (o2 & 0xF8) == 0x70 and o2 != 0x76: return 3, 19, None   # ld (ix+d), r
        if (o2 & 0xC7) == 0x86: return 3, 19, None          # alu a, (ix+d)
        sys.exit('DD/FD %02X at %04X: not in the table' % (o2, pc))
    if op == 0xED:
        if M[pc + 1] == 0xB0: return 2, 16, 21              # ldir (the last turn 16, the others 21)
        sys.exit('ED %02X at %04X: not in the table' % (M[pc + 1], pc))
    if (op & 0xC0) == 0x40 and op != 0x76:
        return 1, (7 if (op & 7) == 6 or (op & 0x38) == 0x30 else 4), None
    if (op & 0xC0) == 0x80: return 1, (7 if (op & 7) == 6 else 4), None
    if (op & 0xC7) == 0x06: return 2, (10 if op == 0x36 else 7), None
    if (op & 0xCF) == 0x01: return 3, 10, None              # ld rr, nn
    if (op & 0xCF) in (0x03, 0x0B): return 1, 6, None       # inc, dec rr
    if (op & 0xC7) in (0x04, 0x05): return 1, (11 if (op & 0x38) == 0x30 else 4), None
    if (op & 0xCF) == 0x09: return 1, 11, None              # add hl, rr
    if (op & 0xCF) == 0xC5: return 1, 11, None              # push
    if (op & 0xCF) == 0xC1: return 1, 10, None              # pop
    if (op & 0xC7) == 0xC6: return 2, 7, None               # alu a, n
    if op in (0x0A, 0x1A, 0x02, 0x12): return 1, 7, None
    if op in (0x3A, 0x32): return 3, 13, None
    if op in (0x2A, 0x22): return 3, 16, None
    if op in (0x07, 0x0F, 0x17, 0x1F, 0x2F, 0x37, 0x3F): return 1, 4, None
    if op == 0xEB: return 1, 4, None
    if op == 0x18: return 2, 12, None
    if op in (0x20, 0x28, 0x30, 0x38): return 2, 7, 12
    if op == 0xC3: return 3, 10, None
    if (op & 0xC7) == 0xC2: return 3, 10, 10                # jp cc
    if op == 0xCD: return 3, 17, None
    if op == 0xC9: return 1, 10, None
    if (op & 0xC7) == 0xC0: return 1, 5, 11                 # ret cc
    sys.exit('%02X at %04X: not in the table' % (op, pc))

def run(a, b):
    t = 0; pc = a; cond = []
    while pc < b:
        ln, tn, tt = one(pc)
        t += tn
        if tt is not None and tt != tn: cond.append('%04X +%d' % (pc, tt - tn))
        pc += ln
    assert pc == b, 'the run %04X-%04X ends inside an instruction' % (a, b)
    return t, cond

def s16(a, n):
    v = 0
    for i in range(n):
        v = (((v << 1) | (v >> 15)) & 0xFFFF) ^ M[a + i]
    return v

assert M[0x1FE8] == 0xC3, 'WRITER is not a jump in the table'
wr = M[0x1FE9] | M[0x1FEA] << 8
qn = M[wr + 23] | M[wr + 24] << 8
po = M[wr + 35] | M[wr + 36] << 8
cx = M[po + 26] | M[po + 27] << 8
print('WRITER %04X (its loop wr_1 %04X, an object taken at %04X), q_next %04X, put_obj %04X, put_cx %04X'
      % (wr, wr + 4, wr + 13, qn, po, cx))
print('sums: WRITER and the %d bytes from it %04X, q_next %04X, put_cx %04X (drc_rt.c: 11CD, E50B, EAC0)'
      % (0xE5, s16(wr, 0xE5), s16(qn, 0x0D), s16(cx, 0x77)))
print('return addresses left on the stack: after "call put_obj" %04X (wr + 37), in put_cx %04X (+ 63h)'
      % (wr + 37, cx + 0x63))
RUNS = [
    ('wr_1 to its jump (the queue empty: taken)', wr + 4, wr + 13),
    ('the entry read, to "call q_next"', wr + 13, wr + 25),
    ('q_next, not at the end ("ret nz" taken)', qn, qn + 8),
    ('q_next, back to the start', qn + 8, qn + 13),
    ('Q_OUT stored, to "call put_obj"', wr + 25, wr + 37),
    ('"jr wr_1"', wr + 37, wr + 39),
    ('put_obj to put_spr', po, po + 33),
    ('put_obj to "jp z, put_cx"', po, po + 28),
    ('put_spr: the size (8: its jump taken)', po + 33, po + 39),
    ('  "ld b, 32"', po + 39, po + 41),
    ('psp_0 to "jr z, psp_1" (Y 0-255: taken)', po + 41, po + 55),
    ('  Y above the top', po + 55, po + 64),
    ('psp_1 to "jr z, psp_2" (X 0-255: taken)', po + 64, po + 74),
    ('  X left of the screen, to psp_3', po + 74, po + 91),
    ('psp_2', po + 91, po + 94),
    ('psp_3 to "jr z, psp_w"', po + 94, po + 130),
    ('the copy to LOCAL_SPR_TABLE and "ret" (LDIR as one turn of 16: 4 bytes are 63 more)', po + 130, po + 147),
    ('put_cx to "ret z"', cx, cx + 10),
    ('put_cx to pcx_1', cx + 10, cx + 33),
    ('pcx_1 to "call put_obj"', cx + 33, cx + 99),
    ('after it, to "jr nz, pcx_1"', cx + 99, cx + 117),
    ('put_cx\'s end', cx + 117, cx + 119),
]
for name, a, b in RUNS:
    t, cond = run(a, b)
    print('%04X-%04X  T %4d  %-62s %s' % (a, b, t, name, '; '.join(cond)))
print('''cv_hle.inc, drc_asm.s:
  a sprite 691 = 171 + 78 + 48 + 215 + 179, and 28 (16x16) or 26, 5 or 33 (Y), 19 or 70 (X)
  a complex object of n parts 384 + 527 n = 154 + 47 + 168 + n (417 + 105) + 5 (n - 1) + 20, and its sprites
  with no part 207 = 154 + 53; an entry of the queue 72 + 40 (or 64) + 71; "jr wr_1" 12; wr_1 37''')
