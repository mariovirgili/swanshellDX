#!/usr/bin/env python3
"""A Game Boy test ROM for ADC A,(HL) and SBC A,(HL) on the cartridge's RAM
(patch 303): MBC1 with 8 KiB of RAM, RAM[A000h] = 5, then over and over
  A = 1, C = 1: ADC A,(HL) -> 7     A = 10, C = 1: SBC A,(HL) -> 4
each in a block of its own that loads HL = A000h (so the recompiler knows
the address is the cartridge's RAM) and starts with the flags in AH (a RET
ends the block before). The results go to the background map as '0' + n.
Right: gbrun.py with GBRUN_TEXT=1 prints "74K" (patch 302 printed "29K":
the ES: prefix was on the SHR that takes C, the operation read DS:).
usage: mkgbadctest.py out.gb"""
import sys

rom = bytearray(0x8000)
rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])     # nop; jp 0150h
rom[0x134:0x13D] = b'ADCSBCCRT'
rom[0x147], rom[0x148], rom[0x149] = 0x03, 0x00, 0x02   # MBC1+RAM+battery, 32 KiB, 8 KiB

code = bytearray()
def here(): return 0x150 + len(code)
def w(v): return bytes([v & 0xFF, v >> 8])

code += bytes([0xF3]) + b'\x31' + w(0xFFFE)            # di; ld sp,FFFEh
code += bytes([0xAF, 0xE0, 0x40])                       # xor a; ldh (40h),a (LCD off)
code += bytes([0x3E, 0x0A, 0xEA]) + w(0x0000)           # ld a,0Ah; ld (0000h),a (RAM on)
code += b'\x21' + w(0xA000) + bytes([0x36, 0x05])       # ld hl,A000h; ld (hl),5
loop = here()

def test(a, op, out):
    global code
    at = len(code)
    code += b'\x01\x00\x00' + bytes([0xC5, 0x3E, a, 0x37, 0xC9])   # ld bc,next; push bc; ld a,n; scf; ret
    nxt = here()
    code[at + 1:at + 3] = w(nxt)
    code += b'\x21' + w(0xA000) + bytes([op, 0xC6, 0x30, 0xEA]) + w(out)  # ld hl,A000h; op a,(hl); add a,'0'; ld (out),a

test(0x01, 0x8E, 0x9800)                                # adc a,(hl)
test(0x0A, 0x9E, 0x9801)                                # sbc a,(hl)
code += bytes([0x3E, ord('K'), 0xEA]) + w(0x9802)       # ld a,'K'; ld (9802h),a
code += b'\xC3' + w(loop)                               # jp loop

rom[0x150:0x150 + len(code)] = code
x = 0
for i in range(0x134, 0x14D): x = (x - rom[i] - 1) & 0xFF
rom[0x14D] = x
open(sys.argv[1], 'wb').write(rom)
