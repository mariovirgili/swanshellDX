#!/usr/bin/env python3
"""A Game Boy test ROM for LD HL, SP + e, ADD SP, e (patch 379) and ADD HL,
SP (patch 380): SP with low bytes 0F, F0, FF, 80, 00, 7F, 08 and e of 0,
1, FFh, 7Fh, 80h, 0Fh, F0h, 10h, 08h, F8h, each with its flags read
(PUSH AF) and not; the results (H, L, F, SP) in the work RAM from C000h.
Right: the same work RAM as with the interpreter (gbrun.py GBRUN_DUMPW=,
400 frames, a build before 379 against this one).
usage: mkgbsptest.py out.gb"""
import sys
rom = bytearray(0x8000)
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])
rom[0x134:0x13D] = b'SPTEST   '
code = bytearray()
def here(): return 0x150 + len(code)
def w(v): return bytes([v & 0xFF, v >> 8])
code += bytes([0xF3]) + b'\x31' + w(0xDFF0)
code += bytes([0xAF, 0xE0, 0x40])
loop = here()
out = 0xC000
k = 0
for S in (0xD00F, 0xD0F0, 0xD0FF, 0xD080, 0xD100, 0xD07F, 0xD008):
    for e in (0, 1, 0xFF, 0x7F, 0x80, 0x0F, 0xF0, 0x10, 0x08, 0xF8):
        # LD HL,SP+e with the flags read (PUSH AF): H, L, F stored
        code += b'\x31' + w(S) + b'\x21' + w(0) + bytes([0xF8, e, 0xF5, 0xC1])   # ld sp,S; ld hl,0; ld hl,sp+e; push af; pop bc
        code += b'\x31' + w(0xDFF0)
        code += bytes([0x7C, 0xEA]) + w(out) + bytes([0x7D, 0xEA]) + w(out + 1) + bytes([0x79, 0xEA]) + w(out + 2)
        out += 3
        # LD HL,SP+e, the flags not read (XOR A after)
        code += b'\x31' + w(S) + bytes([0xF8, e, 0xAF]) + b'\x31' + w(0xDFF0)
        code += bytes([0x7C, 0xEA]) + w(out) + bytes([0x7D, 0xEA]) + w(out + 1)
        out += 2
        # ADD SP,e with the flags read, SP kept with LD (nn),SP
        code += b'\x21' + w(0x1234) + b'\x31' + w(S) + bytes([0xE8, e, 0x08]) + w(out) + bytes([0xF5, 0xC1]) + b'\x31' + w(0xDFF0)
        code += bytes([0x79, 0xEA]) + w(out + 2) + bytes([0x7C, 0xEA]) + w(out + 3)
        out += 4
        # ADD SP,e, the flags not read
        code += b'\x31' + w(S) + bytes([0xE8, e, 0xAF, 0x08]) + w(out) + b'\x31' + w(0xDFF0)
        out += 2
        # ADD HL,SP with HL = S * 7 (flags read; and with Z set before, not read)
        code += b'\x21' + w((S * 7 + e) & 0xFFFF) + b'\x31' + w(S) + bytes([0xAF, 0x39, 0xF5, 0xC1]) + b'\x31' + w(0xDFF0)
        code += bytes([0x7C, 0xEA]) + w(out) + bytes([0x7D, 0xEA]) + w(out + 1) + bytes([0x79, 0xEA]) + w(out + 2)
        out += 3
        code += b'\x21' + w((S * 3 + e * 9) & 0xFFFF) + b'\x31' + w(S) + bytes([0x39, 0xAF]) + b'\x31' + w(0xDFF0)
        code += bytes([0x7C, 0xEA]) + w(out) + bytes([0x7D, 0xEA]) + w(out + 1)
        out += 2
        if len(code) > 0x7000: break
        k += 1
        if k % 4 == 0: code += b'\xC3' + w(here() + 3)   # (a jump now and then: blocks of their own)
code += b'\xC3' + w(loop)
rom[0x150:0x150 + len(code)] = code
x = 0
for i in range(0x134, 0x14D): x = (x - rom[i] - 1) & 0xFF
rom[0x14D] = x
open(sys.argv[1], 'wb').write(rom)
print(len(code), hex(out))
