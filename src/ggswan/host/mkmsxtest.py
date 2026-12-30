#!/usr/bin/env python3
"""
mkmsxtest.py - build synthetic MSX1 test cartridges for msxtest / wssim_msx:
  1. plain 32 KiB cartridge (Screen 2, C-BIOS CHGMOD/FILVRM/LDIRVM/WRTPSG/GTSTCK,
     animated 16x16 sprites + joystick response)
  2. 128 KiB Konami MegaROM (16 x 8 KiB banks, exercises MegaROM auto-detection,
     8K bank switching across 6000h/8000h/A000h, and >64 KiB PSRAM bank cache)
Usage:
  python3 mkmsxtest.py plain out.mx1
  python3 mkmsxtest.py mega  out.mx1
  (and scc, boundary, lowram, ascii16, lowsp, anysp: see each build_ function)
"""
import struct
import sys


class Z80Asm:
    def __init__(self, org):
        self.org = org
        self.buf = bytearray()
        self.labels = {}
        self.fixups = []

    @property
    def pc(self):
        return self.org + len(self.buf)

    def label(self, name):
        self.labels[name] = self.pc

    def emit(self, *bs):
        for b in bs:
            self.buf.append(b & 0xFF)

    def dw(self, val):
        if isinstance(val, str):
            self.fixups.append((len(self.buf), val, 'abs16'))
            self.emit(0, 0)
        else:
            self.emit(val & 0xFF, (val >> 8) & 0xFF)

    def rel(self, name):
        self.fixups.append((len(self.buf), name, 'rel8'))
        self.emit(0)

    def finalize(self):
        for off, name, kind in self.fixups:
            target = self.labels[name]
            if kind == 'abs16':
                self.buf[off] = target & 0xFF
                self.buf[off + 1] = (target >> 8) & 0xFF
            elif kind == 'rel8':
                delta = target - (self.org + off + 1)
                assert -128 <= delta <= 127, f"rel8 out of range: {delta} for {name}"
                self.buf[off] = delta & 0xFF
        return bytes(self.buf)


# MSX1 C-BIOS entry points
CHGMOD = 0x005F
FILVRM = 0x0056
LDIRVM = 0x005C
WRTVDP = 0x0047
WRTPSG = 0x0093
GTSTCK = 0x00D5
GTTRIG = 0x00D8


def build_plain():
    a = Z80Asm(0x4000)
    # MSX ROM header ("AB" + init address)
    a.emit(0x41, 0x42)
    a.dw('start')
    a.dw(0)
    a.dw(0)
    a.dw(0)
    a.emit(0, 0, 0, 0, 0, 0)

    a.label('start')
    a.emit(0xF3)                    # di
    a.emit(0x31); a.dw(0xF380)      # ld sp, 0xF380

    # Screen 2 (Graphics II) via C-BIOS CHGMOD
    a.emit(0x3E, 0x02)              # ld a, 2
    a.emit(0xCD); a.dw(CHGMOD)      # call CHGMOD

    # Enable 16x16 sprites (VDP reg 1 = 0xE2: display on, irq on, 16x16)
    a.emit(0x06, 0xE2)              # ld b, 0xE2
    a.emit(0x0E, 0x01)              # ld c, 1
    a.emit(0xCD); a.dw(WRTVDP)      # call WRTVDP

    # Fill pattern table (0000h..17FFh) with stripes
    a.emit(0x21); a.dw(0x0000)      # ld hl, 0x0000
    a.emit(0x01); a.dw(0x1800)      # ld bc, 0x1800
    a.emit(0x3E, 0xAA)              # ld a, 0xAA
    a.emit(0xCD); a.dw(FILVRM)      # call FILVRM

    # Upload 4 distinct 8x8 tile patterns at tiles 1..4 in all 3 thirds
    for third in (0x0000, 0x0800, 0x1000):
        a.emit(0x21); a.dw('tiles')
        a.emit(0x11); a.dw(third + 8)
        a.emit(0x01); a.dw(32)
        a.emit(0xCD); a.dw(LDIRVM)

    # Fill color table (2000h..37FFh): three different colors per third
    for base, col in ((0x2000, 0xF4), (0x2800, 0xB5), (0x3000, 0x71)):
        a.emit(0x21); a.dw(base)
        a.emit(0x01); a.dw(0x0800)
        a.emit(0x3E, col)
        a.emit(0xCD); a.dw(FILVRM)

    # Populate name table (1800h..1AFFh) with checkerboard of tiles 1..4
    a.emit(0x21); a.dw('nametab')
    a.emit(0x11); a.dw(0x1800)
    a.emit(0x01); a.dw(768)
    a.emit(0xCD); a.dw(LDIRVM)

    # Upload 16x16 sprite pattern 0 at 3800h (32 bytes)
    a.emit(0x21); a.dw('sprpat')
    a.emit(0x11); a.dw(0x3800)
    a.emit(0x01); a.dw(32)
    a.emit(0xCD); a.dw(LDIRVM)

    # Play an AY-3-8910 chord + envelope via C-BIOS WRTPSG
    for reg, val in ((0, 0x55), (1, 0x01), (2, 0xAA), (3, 0x00),
                     (7, 0xB8), (8, 0x0C), (9, 0x10), (11, 0x00), (12, 0x20), (13, 0x0C)):
        a.emit(0x3E, reg)           # ld a, reg
        a.emit(0x1E, val)           # ld e, val
        a.emit(0xCD); a.dw(WRTPSG)  # call WRTPSG

    # Init sprite coords in work RAM (C000h: x, C001h: y, C002h: frame)
    a.emit(0x3E, 40)
    a.emit(0x32); a.dw(0xC000)      # x = 40
    a.emit(0x3E, 48)
    a.emit(0x32); a.dw(0xC001)      # y = 48
    a.emit(0xAF)
    a.emit(0x32); a.dw(0xC002)      # frame = 0

    a.emit(0xFB)                    # ei

    a.label('loop')
    a.emit(0x76)                    # halt (wait VBlank IRQ)

    # Increment frame counter and advance sprite X
    a.emit(0x21); a.dw(0xC002)
    a.emit(0x34)                    # inc (hl)
    a.emit(0x3A); a.dw(0xC000)
    a.emit(0x3C)                    # inc a
    a.emit(0x32); a.dw(0xC000)

    # Read joystick 1 via C-BIOS GTSTCK(1) -> adjust Y if up(1) or down(5)
    a.emit(0x3E, 0x01)
    a.emit(0xCD); a.dw(GTSTCK)
    a.emit(0xFE, 0x01)              # cp 1 (up)
    a.emit(0x20); a.rel('not_up')
    a.emit(0x21); a.dw(0xC001)
    a.emit(0x35)                    # dec (hl)
    a.label('not_up')
    a.emit(0xFE, 0x05)              # cp 5 (down)
    a.emit(0x20); a.rel('not_dn')
    a.emit(0x21); a.dw(0xC001)
    a.emit(0x34)                    # inc (hl)
    a.label('not_dn')

    # Read trigger 1 via C-BIOS GTTRIG(1)
    a.emit(0x3E, 0x01)
    a.emit(0xCD); a.dw(GTTRIG)
    a.emit(0x32); a.dw(0xC003)      # store trigger state

    # Build 4 sprite entries in RAM at C010h..C020h (+ D0h terminator)
    a.emit(0x21); a.dw(0xC010)      # dst = C010h
    a.emit(0x3A); a.dw(0xC001)      # y
    a.emit(0x47)                    # b = y
    a.emit(0x3A); a.dw(0xC000)      # x
    a.emit(0x4F)                    # c = x
    for i, color in enumerate((0x0F, 0x08, 0x0A, 0x03)):
        a.emit(0x70)                # ld (hl), b (y)
        a.emit(0x23)
        a.emit(0x71)                # ld (hl), c (x)
        a.emit(0x23)
        a.emit(0x36, 0x00)          # pat 0
        a.emit(0x23)
        a.emit(0x36, color)         # color
        a.emit(0x23)
        # offset next sprite
        a.emit(0x78); a.emit(0xC6, 20); a.emit(0x47)  # b += 20
        a.emit(0x79); a.emit(0xC6, 32); a.emit(0x4F)  # c += 32
    a.emit(0x36, 0xD0)              # terminator

    # Copy SAT to VRAM 1B00h via LDIRVM
    a.emit(0x21); a.dw(0xC010)
    a.emit(0x11); a.dw(0x1B00)
    a.emit(0x01); a.dw(17)
    a.emit(0xCD); a.dw(LDIRVM)

    a.emit(0xC3); a.dw('loop')      # jp loop

    # Tile patterns (4 tiles x 8 bytes)
    a.label('tiles')
    a.emit(0xFF, 0x81, 0xBD, 0xA5, 0xA5, 0xBD, 0x81, 0xFF)  # tile 1: box
    a.emit(0x18, 0x3C, 0x7E, 0xFF, 0xFF, 0x7E, 0x3C, 0x18)  # tile 2: diamond
    a.emit(0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55)  # tile 3: checker
    a.emit(0x00, 0x7E, 0x42, 0x5A, 0x5A, 0x42, 0x7E, 0x00)  # tile 4: ring

    # 16x16 sprite pattern (32 bytes = 4 quadrants of 8 bytes)
    a.label('sprpat')
    a.emit(0x0F, 0x1F, 0x3F, 0x7F, 0x7F, 0xFF, 0xFF, 0xFF)
    a.emit(0xFF, 0xFF, 0xFF, 0x7F, 0x7F, 0x3F, 0x1F, 0x0F)
    a.emit(0xF0, 0xF8, 0xFC, 0xFE, 0xFE, 0xFF, 0xFF, 0xFF)
    a.emit(0xFF, 0xFF, 0xFF, 0xFE, 0xFE, 0xFC, 0xF8, 0xF0)

    # Name table (32 x 24 = 768 bytes)
    a.label('nametab')
    for r in range(24):
        for c in range(32):
            a.emit(1 + ((r + c) & 3))

    code = a.finalize()
    rom = bytearray([0xFF] * 32768)
    rom[:len(code)] = code
    return bytes(rom)


def build_mega():
    """128 KiB (16 x 8 KiB) Konami MegaROM testing all 16 banks + PSRAM cache."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42)
    a.dw('start')
    a.dw(0); a.dw(0); a.dw(0)
    a.emit(0, 0, 0, 0, 0, 0)

    a.label('start')
    a.emit(0xF3)                    # di
    a.emit(0x31); a.dw(0xF380)      # ld sp, 0xF380

    # Map page 2 (8000h-BFFFh) to the same primary slot as page 1 (4000h-7FFFh)
    # via standard MSX1 BIOS RSLREG (0138h) + ENASLT (0024h), as real MegaROMs do.
    a.emit(0xCD); a.dw(0x0138)      # call RSLREG -> A = PPI port A
    a.emit(0x0F); a.emit(0x0F)      # rrca; rrca (page 1 slot -> bits 0..1)
    a.emit(0xE6, 0x03)              # and 3
    a.emit(0x26, 0x80)              # ld h, 0x80 (page 2)
    a.emit(0xCD); a.dw(0x0024)      # call ENASLT

    # Screen 1 via C-BIOS CHGMOD
    a.emit(0x3E, 0x01)
    a.emit(0xCD); a.dw(CHGMOD)

    # Test Konami bank switching across ALL 16 banks (0..15) in 6000h, 8000h, A000h.
    # Each bank k has signature byte (0xA0 ^ k) at offset 0x0000 and (0x50 + k) at 0x1FFF.
    # Extra explicit Konami writes so mapper heuristic strongly classifies MSX_MAP_KONAMI.
    a.emit(0x3E, 0x01); a.emit(0x32); a.dw(0x6000)
    a.emit(0x3E, 0x02); a.emit(0x32); a.dw(0x8000)
    a.emit(0x3E, 0x03); a.emit(0x32); a.dw(0xA000)
    a.emit(0x3E, 0x04); a.emit(0x32); a.dw(0x6000)
    a.emit(0x3E, 0x05); a.emit(0x32); a.dw(0x8000)
    a.emit(0x3E, 0x06); a.emit(0x32); a.dw(0xA000)

    # Loop D = 1..15: map D at 6000h, (D^7) at 8000h, (15-D) at A000h and verify signatures
    a.emit(0x16, 0x01)              # ld d, 1
    a.label('bank_loop')
    # Map bank D at 6000h
    a.emit(0x7A)                    # ld a, d
    a.emit(0x32); a.dw(0x6000)
    # Map bank (D ^ 7) at 8000h
    a.emit(0x7A); a.emit(0xEE, 0x07)
    a.emit(0x32); a.dw(0x8000)
    # Map bank (16 - D) at A000h
    a.emit(0x3E, 16); a.emit(0x92)  # sub d
    a.emit(0x32); a.dw(0xA000)

    # Check [6000h] == (0xA0 ^ D)
    a.emit(0x7A); a.emit(0xEE, 0xA0)
    a.emit(0x47)                    # ld b, a
    a.emit(0x3A); a.dw(0x6000)
    a.emit(0xB8)                    # cp b
    a.emit(0xC2); a.dw('fail')

    # Check [7FFFh] == (0x50 + D)
    a.emit(0x7A); a.emit(0xC6, 0x50)
    a.emit(0x47)
    a.emit(0x3A); a.dw(0x7FFF)
    a.emit(0xB8)
    a.emit(0xC2); a.dw('fail')

    # Check [A000h] == (0xA0 ^ (16 - D))
    a.emit(0x3E, 16); a.emit(0x92); a.emit(0xEE, 0xA0)
    a.emit(0x47)
    a.emit(0x3A); a.dw(0xA000)
    a.emit(0xB8)
    a.emit(0xC2); a.dw('fail')

    # Store verified bank counter in RAM E000h
    a.emit(0x7A)
    a.emit(0x32); a.dw(0xE000)

    a.emit(0x14)                    # inc d
    a.emit(0x7A); a.emit(0xFE, 16)
    a.emit(0x20); a.rel('bank_loop')

    # PASS! Map bank 15 at 8000h and copy its pattern block into VRAM tile 'A' (0x0208)
    a.emit(0x3E, 15); a.emit(0x32); a.dw(0x8000)
    a.emit(0x21); a.dw(0x8010)      # pattern in bank 15
    a.emit(0x11); a.dw(0x0008)      # VRAM pattern tile 1
    a.emit(0x01); a.dw(16)
    a.emit(0xCD); a.dw(LDIRVM)

    # Fill name table (1800h) with tile 1 and colors (2000h) green on dark green (0x32)
    a.emit(0x21); a.dw(0x1800); a.emit(0x01); a.dw(768); a.emit(0x3E, 0x01); a.emit(0xCD); a.dw(FILVRM)
    a.emit(0x21); a.dw(0x2000); a.emit(0x01); a.dw(32);  a.emit(0x3E, 0xF3); a.emit(0xCD); a.dw(FILVRM)
    # Green border (VDP reg 7 = 0x03) + status 0xAA at E001h
    a.emit(0x06, 0x03); a.emit(0x0E, 0x07); a.emit(0xCD); a.dw(WRTVDP)
    a.emit(0x3E, 0xAA); a.emit(0x32); a.dw(0xE001)
    a.emit(0xFB)
    a.label('done')
    a.emit(0x76)
    a.emit(0x18); a.rel('done')

    a.label('fail')
    # Red border (VDP reg 7 = 0x08) + status 0xEE at E001h
    a.emit(0x06, 0x08); a.emit(0x0E, 0x07); a.emit(0xCD); a.dw(WRTVDP)
    a.emit(0x3E, 0xEE); a.emit(0x32); a.dw(0xE001)
    a.emit(0xFB)
    a.label('fail_loop')
    a.emit(0x76)
    a.emit(0x18); a.rel('fail_loop')

    code = a.finalize()
    assert len(code) <= 8192
    rom = bytearray([0xFF] * (16 * 8192))
    rom[:len(code)] = code
    for k in range(1, 16):
        base = k * 8192
        rom[base + 0x0000] = 0xA0 ^ k
        rom[base + 0x1FFF] = 0x50 + k
        # Put a distinct tile pattern at offset 0x0010 in each bank
        pat = bytes([0xFF, 0x81, 0xA5, 0x99, 0x99, 0xA5, 0x81, 0xFF,
                     0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA])
        rom[base + 0x0010:base + 0x0020] = pat
    return bytes(rom)



def build_scc():
    """128 KiB Konami SCC MegaROM testing SCC regs, C-BIOS HLE, IN A,(A2h), and low-RAM OUTI."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42)
    a.dw('start')
    a.dw(0); a.dw(0); a.dw(0)
    a.emit(0, 0, 0, 0, 0, 0)

    a.label('start')
    a.emit(0xF3)                    # di
    a.emit(0x31); a.dw(0xF380)      # ld sp, 0xF380

    # Map page 2 (8000h-BFFFh) to Slot 1 (cartridge) via RSLREG + ENASLT
    a.emit(0xCD); a.dw(0x0138)      # call RSLREG
    a.emit(0x0F); a.emit(0x0F)
    a.emit(0xE6, 0x03)
    a.emit(0x26, 0x80)
    a.emit(0xCD); a.dw(0x0024)      # call ENASLT

    # Screen 1 via CHGMOD
    a.emit(0x3E, 0x01)
    a.emit(0xCD); a.dw(CHGMOD)

    # Konami SCC mapper writes (also ensures auto-detect picks MSX_MAP_KONAMI_SCC)
    a.emit(0x3E, 0x00); a.emit(0x32); a.dw(0x5000)
    a.emit(0x3E, 0x01); a.emit(0x32); a.dw(0x7000)
    a.emit(0x3E, 0x02); a.emit(0x32); a.dw(0x9000)
    a.emit(0x3E, 0x03); a.emit(0x32); a.dw(0xB000)
    a.emit(0x3E, 0x05); a.emit(0x32); a.dw(0x7000)
    a.emit(0x3E, 0x07); a.emit(0x32); a.dw(0xB000)

    # Enable SCC at 9800h-98FFh via raw bank value 0x3F at 9000h
    a.emit(0x3E, 0x3F); a.emit(0x32); a.dw(0x9000)

    # Write 32-byte sawtooth waveform to SCC ch 0 (9800h-981Fh) and read back [9805h]
    a.emit(0x21); a.dw(0x9800)
    a.emit(0x06, 32)
    a.emit(0x3E, 0x80)
    a.label('scc_wloop')
    a.emit(0x77)                    # ld (hl), a
    a.emit(0x23)                    # inc hl
    a.emit(0xC6, 0x08)              # add a, 8
    a.emit(0x10); a.rel('scc_wloop')
    a.emit(0x3A); a.dw(0x9805)      # expected 0x80 + 5*8 = 0xA8
    a.emit(0xFE, 0xA8)
    a.emit(0xC2); a.dw('fail')

    # Configure SCC ch 0..3 freq/vol and enable mask 0x0F
    a.emit(0x3E, 0x40); a.emit(0x32); a.dw(0x9880)  # ch0 freq lo
    a.emit(0x3E, 0x01); a.emit(0x32); a.dw(0x9881)  # ch0 freq hi
    a.emit(0x3E, 0x0C); a.emit(0x32); a.dw(0x988A)  # ch0 vol = 12
    a.emit(0x3E, 0x0F); a.emit(0x32); a.dw(0x988F)  # enable ch 0..3

    # Test WRTVRM (004Dh) + RDVRM (004Ah) round-trip at VRAM 0x0300
    a.emit(0x21); a.dw(0x0300)
    a.emit(0x3E, 0x5A)
    a.emit(0xCD); a.dw(0x004D)      # WRTVRM
    a.emit(0x3E, 0x00)
    a.emit(0x21); a.dw(0x0300)
    a.emit(0xCD); a.dw(0x004A)      # RDVRM
    a.emit(0xFE, 0x5A)
    a.emit(0xC2); a.dw('fail')

    # Test FILVRM (0056h) + LDIRMV (0059h) + LDIRVM (005Ch)
    a.emit(0x21); a.dw(0x0008)      # tile 1 pattern in VRAM
    a.emit(0x01); a.dw(8)
    a.emit(0x3E, 0xC3)
    a.emit(0xCD); a.dw(FILVRM)
    a.emit(0x21); a.dw(0x0008)      # VRAM src
    a.emit(0x11); a.dw(0xC200)      # low RAM dst (C000h-DFFFh)
    a.emit(0x01); a.dw(8)
    a.emit(0xCD); a.dw(0x0059)      # LDIRMV
    a.emit(0x3A); a.dw(0xC204)
    a.emit(0xFE, 0xC3)
    a.emit(0xC2); a.dw('fail')

    # Test low-RAM OUTI / JR NZ burst (from C200h -> VRAM 0x0010, tile 2)
    a.emit(0xF3)
    a.emit(0x3E, 0x10); a.emit(0xD3, 0x99)
    a.emit(0x3E, 0x40); a.emit(0xD3, 0x99)
    a.emit(0x21); a.dw(0xC200)
    a.emit(0x0E, 0x98)
    a.emit(0x06, 0x08)
    a.label('outi_lo')
    a.emit(0xED, 0xA3)              # outi
    a.emit(0x20); a.rel('outi_lo')  # jr nz, outi_lo

    # Verify tile 2 byte via RDVRM at 0x0013
    a.emit(0x21); a.dw(0x0013)
    a.emit(0xCD); a.dw(0x004A)
    a.emit(0xFE, 0xC3)
    a.emit(0xC2); a.dw('fail')

    # Test direct IN A,(A2h) on PSG R0, R14, R15
    a.emit(0x3E, 0x00); a.emit(0xD3, 0xA0)
    a.emit(0x3E, 0x77); a.emit(0xD3, 0xA1)
    a.emit(0x3E, 0x00); a.emit(0xD3, 0xA0)
    a.emit(0xDB, 0xA2)              # IN A,(A2h) -> 0x77
    a.emit(0xFE, 0x77)
    a.emit(0xC2); a.dw('fail')

    # Test SNSMAT (0141h), GTSTCK (00D5h), GTTRIG (00D8h)
    a.emit(0x3E, 0x08); a.emit(0xCD); a.dw(0x0141)
    a.emit(0x32); a.dw(0xE010)
    a.emit(0x3E, 0x01); a.emit(0xCD); a.dw(GTSTCK)
    a.emit(0x32); a.dw(0xE011)
    a.emit(0x3E, 0x01); a.emit(0xCD); a.dw(GTTRIG)
    a.emit(0x32); a.dw(0xE012)

    # Fill name table with tile 2 and colors cyan on dark blue
    a.emit(0x21); a.dw(0x1800); a.emit(0x01); a.dw(768); a.emit(0x3E, 0x02); a.emit(0xCD); a.dw(FILVRM)
    a.emit(0x21); a.dw(0x2000); a.emit(0x01); a.dw(32);  a.emit(0x3E, 0x74); a.emit(0xCD); a.dw(FILVRM)
    a.emit(0x06, 0x04); a.emit(0x0E, 0x07); a.emit(0xCD); a.dw(WRTVDP)
    a.emit(0x3E, 0xAA); a.emit(0x32); a.dw(0xE001)
    a.emit(0xFB)
    a.label('done')
    a.emit(0x76)
    a.emit(0x18); a.rel('done')

    a.label('fail')
    a.emit(0x06, 0x08); a.emit(0x0E, 0x07); a.emit(0xCD); a.dw(WRTVDP)
    a.emit(0x3E, 0xEE); a.emit(0x32); a.dw(0xE001)
    a.emit(0xFB)
    a.label('fail_loop')
    a.emit(0x76)
    a.emit(0x18); a.rel('fail_loop')

    code = a.finalize()
    assert len(code) <= 8192
    rom = bytearray([0xFF] * (16 * 8192))
    rom[:len(code)] = code
    return bytes(rom)

def build_boundary():
    """128 KiB ASCII8 ROM: stale cross-bank immediate + non-SCC low-RAM OUTI."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42); a.dw('start')
    a.emit(*([0] * 12))
    a.label('start')
    a.emit(0xF3)                    # DI
    a.emit(0xDB, 0xA8, 0xF6, 0xC0, 0xD3, 0xA8)  # page 3 -> RAM
    a.emit(0x31); a.dw(0xF380)
    for bank, expected in ((1, 0x11), (2, 0x22), (1, 0x11), (2, 0x22)):
        a.emit(0x3E, bank, 0x32); a.dw(0x6800)    # ASCII8 page 6000h
        a.emit(0xCD); a.dw('check')               # same inner call site
        a.emit(0xFE, expected, 0xC2); a.dw('fail')
    # Low-RAM -> VRAM OUTI burst, still exercising native DRC (not SCC).
    a.emit(0x21); a.dw(0xC200)
    a.emit(0x06, 32, 0x3E, 0xA5)
    a.label('fill')
    a.emit(0x77, 0x23, 0x10); a.rel('fill')
    a.emit(0x3E, 0x10, 0xD3, 0x99, 0x3E, 0x40, 0xD3, 0x99)
    a.emit(0x21); a.dw(0xC200)
    a.emit(0x06, 32, 0x0E, 0x98)
    a.label('burst')
    a.emit(0xED, 0xA3, 0x20); a.rel('burst')
    a.emit(0x3E, 0x2F, 0xD3, 0x99, 0xAF, 0xD3, 0x99)
    a.emit(0xDB, 0x98, 0xFE, 0xA5, 0xC2); a.dw('fail')
    a.emit(0x3E, 0xAA, 0x32); a.dw(0xE001)
    a.emit(0x3E, 0x02, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)
    a.label('done'); a.emit(0x76, 0x18); a.rel('done')
    a.label('fail')
    a.emit(0x3E, 0xEE, 0x32); a.dw(0xE001)
    a.emit(0x3E, 0x08, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)
    a.label('fail_loop'); a.emit(0x76, 0x18); a.rel('fail_loop')
    a.label('check'); a.emit(0xCD); a.dw(0x5FFF); a.emit(0xC9)
    code = a.finalize()
    assert len(code) < 0x1FFF
    rom = bytearray([0xFF] * (16 * 8192))
    rom[:len(code)] = code
    rom[0x1FFF] = 0x3E             # LD A,n crosses 5FFFh -> 6000h
    rom[0x2000:0x2002] = bytes((0x11, 0xC9))
    rom[0x4000:0x4002] = bytes((0x22, 0xC9))
    return bytes(rom)


def build_lowram():
    """32 KiB plain ROM. Verify native Low-RAM writes through HL, DE, IX/IY and nn."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42); a.dw('start'); a.emit(*([0] * 12))
    a.label('start'); a.emit(0xF3, 0xDB, 0xA8, 0xE6, 0x3F, 0xF6, 0xC0, 0xD3, 0xA8)
    a.emit(0x31); a.dw(0xF380)
    # LD (nn),A; LD (HL),r; LD (HL),n; LD (DE),A; LD (BC),A
    a.emit(0x3E, 0xA1, 0x32); a.dw(0xC000)
    a.emit(0x21); a.dw(0xC001); a.emit(0x77, 0x23, 0x36, 0xB2)
    a.emit(0x11); a.dw(0xC003); a.emit(0x12)
    a.emit(0x01); a.dw(0xC004); a.emit(0x02)
    # IX/IY positive/negative displacement, crossing CFFF/D000 and DFFF/E000.
    a.emit(0xDD, 0x21); a.dw(0xCFFF); a.emit(0xDD, 0x36, 1, 0xC3)
    a.emit(0xFD, 0x21); a.dw(0xE000); a.emit(0xFD, 0x77, 0xFF)
    a.emit(0xDD, 0x21); a.dw(0xDFFF); a.emit(0xDD, 0x36, 1, 0xD4)
    for addr, val in ((0xC000,0xA1),(0xC001,0xA1),(0xC002,0xB2),
                      (0xC003,0xA1),(0xC004,0xA1),(0xD000,0xC3),
                      (0xDFFF,0xA1),(0xE000,0xD4)):
        a.emit(0x3A); a.dw(addr); a.emit(0xFE, val, 0xC2); a.dw('fail')
    # Plain ROM write must be ignored, no alias into RAM window.
    a.emit(0x3E, 0x99, 0x32); a.dw(0x4000)
    a.emit(0x3A); a.dw(0x4000); a.emit(0xFE, 0x41, 0xC2); a.dw('fail')
    a.emit(0x3E, 0xAA, 0x32); a.dw(0xE001)
    a.emit(0x3E, 2, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)
    a.label('done'); a.emit(0x76, 0x18); a.rel('done')
    a.label('fail'); a.emit(0x3E, 0xEE, 0x32); a.dw(0xE001)
    a.emit(0x3E, 8, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)
    a.emit(0xC3); a.dw('done')
    code = a.finalize()
    return code + bytes([0xFF]) * (32768 - len(code))


def build_lowsp():
    """32 KiB plain ROM. The stack in low RAM (D000h, SDCC's homebrew):
    PUSH, POP, CALL, RET, EX (SP),HL, PUSH IX / POP IY, ADD HL,SP, LD SP,HL
    inside low RAM and back to E000h-FFFFh, interrupts taken with SP there,
    each frame; C200h counts the frames, C202h the checks passed."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42); a.dw('start'); a.emit(*([0] * 12))
    a.label('start'); a.emit(0xF3, 0xDB, 0xA8, 0xE6, 0x3F, 0xF6, 0xC0, 0xD3, 0xA8)
    a.emit(0x31); a.dw(0xF380)                       # ld sp, F380h
    a.emit(0x21); a.dw(0); a.emit(0x22); a.dw(0xC200); a.emit(0x22); a.dw(0xC202)
    a.label('main')
    a.emit(0xFB, 0x76)                               # ei; halt (SP high)
    a.emit(0x31); a.dw(0xD000)                       # ld sp, D000h
    # 1: PUSH / POP
    a.emit(0x01); a.dw(0x1234); a.emit(0x11); a.dw(0x5678); a.emit(0x21); a.dw(0x9ABC)
    a.emit(0xC5, 0xD5, 0xE5, 0xC1, 0xD1, 0xE1)       # push bc, de, hl; pop bc, de, hl
    a.emit(0x78, 0xFE, 0x9A, 0xC2); a.dw('fail')     # ld a,b; cp 9Ah
    a.emit(0x7D, 0xFE, 0x34, 0xC2); a.dw('fail')     # ld a,l; cp 34h
    a.emit(0x7A, 0xFE, 0x56, 0xC2); a.dw('fail')     # ld a,d; cp 56h
    # 2: CALL / RET, nested; SP seen by the inner one
    a.emit(0xCD); a.dw('sub1')
    a.emit(0x21); a.dw(0); a.emit(0x39)              # ld hl,0; add hl,sp
    a.emit(0x7C, 0xFE, 0xD0, 0xC2); a.dw('fail')     # ld a,h; cp D0h
    a.emit(0x7D, 0xFE, 0x00, 0xC2); a.dw('fail')
    # 3: EX (SP),HL
    a.emit(0x21); a.dw(0x1111); a.emit(0xE5); a.emit(0x21); a.dw(0x2222)
    a.emit(0xE3, 0xD1)                               # ex (sp),hl; pop de
    a.emit(0x7A, 0xFE, 0x22, 0xC2); a.dw('fail')
    a.emit(0x7C, 0xFE, 0x11, 0xC2); a.dw('fail')
    # 4: PUSH IX / POP IY; PUSH AF / POP BC (the flags)
    a.emit(0xDD, 0x21); a.dw(0x4321); a.emit(0xDD, 0xE5, 0xFD, 0xE1)
    a.emit(0xFD, 0xE5, 0xE1, 0x7C, 0xFE, 0x43, 0xC2); a.dw('fail')   # push iy; pop hl; ld a,h
    a.emit(0x3E, 0x5A, 0x37, 0xF5, 0xC1)             # ld a,5Ah; scf; push af; pop bc
    a.emit(0x78, 0xFE, 0x5A, 0xC2); a.dw('fail')
    a.emit(0xCB, 0x41, 0xCA); a.dw('fail')           # bit 0,c; jp z
    # 5: an interrupt taken with SP in low RAM
    a.emit(0xFB, 0x76, 0xF3)                         # ei; halt; di
    a.emit(0x21); a.dw(0); a.emit(0x39)
    a.emit(0x7C, 0xFE, 0xD0, 0xC2); a.dw('fail')
    # 6: 32 words pushed in a loop, popped and added
    a.emit(0x06, 32, 0x21); a.dw(0x0101)
    a.label('pl'); a.emit(0xE5, 0x23, 0x10); a.rel('pl')       # push hl; inc hl; djnz
    a.emit(0x06, 32, 0x11); a.dw(0)
    a.label('ql'); a.emit(0xE1, 0x19, 0xEB, 0x10); a.rel('ql') # pop hl; add hl,de; ex de,hl; djnz
    a.emit(0x7A, 0xFE, (32 * 0x0101 + 32 * 31 // 2) >> 8 & 255, 0xC2); a.dw('fail')
    a.emit(0x7B, 0xFE, (32 * 0x0101 + 32 * 31 // 2) & 255, 0xC2); a.dw('fail')
    # 7: LD SP,HL in low RAM, then up to F000h and back (SDCC's frames)
    a.emit(0x21); a.dw(0xC900); a.emit(0xF9)         # ld hl,C900h; ld sp,hl
    a.emit(0x01); a.dw(0xBEEF); a.emit(0xC5, 0xE1)   # push bc; pop hl
    a.emit(0x7C, 0xFE, 0xBE, 0xC2); a.dw('fail')
    a.emit(0x21); a.dw(0xF000); a.emit(0xF9, 0xC5, 0xD1)       # ld sp,hl (high); push bc; pop de
    a.emit(0x7A, 0xFE, 0xBE, 0xC2); a.dw('fail')
    a.emit(0x21); a.dw(0xD000); a.emit(0xF9)
    a.emit(0xCD); a.dw('sub1')
    # passed: count, then SP high again
    a.emit(0x2A); a.dw(0xC202); a.emit(0x23, 0x22); a.dw(0xC202)
    a.emit(0x31); a.dw(0xF380)
    a.emit(0x2A); a.dw(0xC200); a.emit(0x23, 0x22); a.dw(0xC200)
    a.emit(0x7D, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99) # the backdrop: the count
    a.emit(0xC3); a.dw('main')
    a.label('sub1'); a.emit(0xC5, 0xCD); a.dw('sub2'); a.emit(0xC1, 0xC9)
    a.label('sub2')
    a.emit(0x21); a.dw(0); a.emit(0x39)              # SP = D000h - 6 (or C900h... - 6)
    a.emit(0x7D, 0xE6, 0x0F, 0xFE, 0x0A, 0xC2); a.dw('fail')
    a.emit(0xC9)
    a.label('done'); a.emit(0x76, 0x18); a.rel('done')
    a.label('fail'); a.emit(0x31); a.dw(0xF380); a.emit(0x3E, 0xEE, 0x32); a.dw(0xE001)
    a.emit(0x3E, 8, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)
    a.emit(0xC3); a.dw('done')
    code = a.finalize()
    return code + bytes([0xFF]) * (32768 - len(code))


def build_anysp():
    """128 KiB Konami MegaROM. SP put on tables in the cartridge and read
    with POPs (L'Abbaye des Morts' music; msxswan's blocks for SP anywhere,
    patch 595), each frame: from the ordinary stack and from one in low RAM,
    with jumps between the POPs, a word across two 8 KiB pages whose banks
    are not neighbours (5FFFh: bank 0 and bank 5; 7FFFh: bank 5 and bank 6),
    a table in RAM, ADD HL,SP / LD SP,HL, a loop of POPs, ports and JP (HL)
    on the way. E002h counts the frames, E004h the frames whose checks all
    passed; E001h is EEh after a check that failed."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42); a.dw('start'); a.emit(*([0] * 12))
    def chk(ld_a_r, v):                              # ld a,r; cp v; jp nz,fail
        a.emit(ld_a_r, 0xFE, v & 0xFF, 0xC2); a.dw('fail')
    def chk16(hi, lo, v):
        chk(hi, v >> 8); chk(lo, v)
    B, C, D, E, H, L = 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D
    def sp_save(): a.emit(0xED, 0x73); a.dw(0xE010)  # ld (E010h),sp
    def sp_back(): a.emit(0xED, 0x7B); a.dw(0xE010)  # ld sp,(E010h)
    a.label('start'); a.emit(0xF3)
    a.emit(0x31); a.dw(0xF380)                       # ld sp, F380h
    a.emit(0xCD); a.dw(0x0138)                       # RSLREG
    a.emit(0x0F, 0x0F, 0xE6, 0x03, 0x26, 0x80)       # rrca; rrca; and 3; ld h,80h
    a.emit(0xCD); a.dw(0x0024)                       # ENASLT: page 2 the cartridge
    for k, reg in ((1, 0x6000), (2, 0x8000), (3, 0xA000), (5, 0x6000), (6, 0x8000), (7, 0xA000)):
        a.emit(0x3E, k, 0x32); a.dw(reg)             # ld a,k; ld (reg),a
    a.emit(0x21); a.dw(0); a.emit(0x22); a.dw(0xE002); a.emit(0x22); a.dw(0xE004)
    a.emit(0x21); a.dw(0x1357); a.emit(0x22); a.dw(0xE020)   # (a table in RAM)
    a.emit(0x21); a.dw(0x2468); a.emit(0x22); a.dw(0xE022)
    a.label('main')
    a.emit(0xFB, 0x76, 0xF3)                         # ei; halt; di
    # 1: POP BC, DE, HL, AF, IX, IY from the ROM, the ordinary stack before and after
    sp_save(); a.emit(0x31); a.dw('tab1')            # ld sp,tab1
    a.emit(0xC1, 0xD1, 0xE1, 0xF1, 0xDD, 0xE1, 0xFD, 0xE1)
    sp_back()
    a.emit(0xD2); a.dw('fail')                       # jp nc,fail (F = C1h)
    a.emit(0xFE, 0xA5, 0xC2); a.dw('fail')           # cp A5h
    chk16(B, C, 0x1234); chk16(D, E, 0x5678); chk16(H, L, 0x9ABC)
    a.emit(0xDD, 0xE5, 0xE1); chk16(H, L, 0x4321)    # push ix; pop hl
    a.emit(0xFD, 0xE5, 0xE1); chk16(H, L, 0x8765)    # push iy; pop hl
    # 2: LD SP,HL, jumps between the POPs
    sp_save(); a.emit(0x21); a.dw('tab2'); a.emit(0xF9)
    a.emit(0xD1, 0x7B, 0xFE, 0x11, 0x20); a.rel('f1')        # pop de; ld a,e; cp 11h; jr nz
    a.emit(0xC1, 0x78, 0xB1, 0x28); a.rel('f1')              # pop bc; ld a,b; or c; jr z
    a.emit(0x03, 0xE1, 0x09, 0xEB)                           # inc bc; pop hl; add hl,bc; ex de,hl
    a.emit(0x38); a.rel('f1')                                # jr c (no carry: 3000h + 2223h)
    a.emit(0xE1, 0xCB, 0x7C, 0x28); a.rel('f1')              # pop hl; bit 7,h; jr z
    sp_back()
    chk16(D, E, 0x5223); chk16(H, L, 0xC0DE); chk16(B, C, 0x2223)
    a.emit(0x18); a.rel('t3')
    a.label('f1'); a.emit(0xC3); a.dw('fail')
    a.label('t3')
    # 3: a word across two pages: 5FFFh (bank 0's last byte, bank 5's first), 7FFFh
    sp_save(); a.emit(0x31); a.dw(0x5FFF); a.emit(0xE1, 0xD1); sp_back()
    chk16(H, L, 0x1234); chk16(D, E, 0xCDEF)
    sp_save(); a.emit(0x21); a.dw(0x7FFF); a.emit(0xF9, 0xC1, 0xDD, 0xE1); sp_back()
    chk16(B, C, 0x5678)
    a.emit(0xDD, 0xE5, 0xE1); chk16(H, L, 0x0F1E)
    # 4: from a stack in low RAM; then a table in RAM, and back
    a.emit(0x31); a.dw(0xD000); a.emit(0xCD); a.dw('sub1')
    sp_save(); a.emit(0x21); a.dw('tab1'); a.emit(0xF9, 0xC1, 0xD1)
    a.emit(0x31); a.dw(0xE020); a.emit(0xE1)         # ld sp,E020h; pop hl
    a.emit(0x39, 0xDD, 0xE1)                         # add hl,sp; pop ix
    sp_back()
    chk16(B, C, 0x1234); chk16(D, E, 0x5678); chk16(H, L, (0x1357 + 0xE022) & 0xFFFF)
    a.emit(0xDD, 0xE5, 0xE1); chk16(H, L, 0x2468)
    a.emit(0xCD); a.dw('sub1')
    a.emit(0x21); a.dw(0); a.emit(0x39); chk16(H, L, 0xD000)
    # 5: ADD HL,SP / LD SP,HL with SP in the ROM
    sp_save(); a.emit(0x31); a.dw('tab1'); a.emit(0x21); a.dw(4)
    a.emit(0x39, 0xF9, 0xD1, 0x33, 0x33, 0xC1, 0x3B, 0x3B, 0x3B, 0x3B, 0xE1)   # add hl,sp; ld sp,hl; pop de; inc sp x2; pop bc; dec sp x4; pop hl
    sp_back()
    chk16(D, E, 0x9ABC); chk16(B, C, 0x4321); chk16(H, L, 0xA5C1)
    # 6: 32 words added in a loop
    sp_save(); a.emit(0x31); a.dw('tab4'); a.emit(0x06, 32, 0x11); a.dw(0)
    a.label('l6'); a.emit(0xE1, 0x19, 0xEB, 0x10); a.rel('l6')   # pop hl; add hl,de; ex de,hl; djnz
    sp_back()
    chk16(D, E, sum(0x0301 + 0x0107 * k for k in range(32)) & 0xFFFF)
    # 7: ports with SP in the ROM (what such a block may not hold), POPs after
    sp_save(); a.emit(0x31); a.dw('tab1'); a.emit(0xC1)
    a.emit(0x3A); a.dw(0xE002); a.emit(0xE6, 0x0F, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)   # the backdrop: the count
    a.emit(0xD1, 0x08, 0xE1, 0x08)                   # pop de; ex af,af'; pop hl; ex af,af'
    sp_back()
    chk16(B, C, 0x1234); chk16(D, E, 0x5678); chk16(H, L, 0x9ABC)
    # 8: JP (HL) and JP (IX) with SP in the ROM
    sp_save(); a.emit(0x31); a.dw('tab1'); a.emit(0xC1, 0x21); a.dw('j8'); a.emit(0xE9)
    a.emit(0xC3); a.dw('fail')
    a.label('j8'); a.emit(0xD1, 0xDD, 0x21); a.dw('k8'); a.emit(0xDD, 0xE9)
    a.emit(0xC3); a.dw('fail')
    a.label('k8'); a.emit(0xE1)
    sp_back()
    chk16(B, C, 0x1234); chk16(D, E, 0x5678); chk16(H, L, 0x9ABC)
    # 9: the stack in low RAM as it was: PUSH / POP there
    a.emit(0x01); a.dw(0xBEEF); a.emit(0xC5, 0xE1); chk16(H, L, 0xBEEF)
    a.emit(0x21); a.dw(0); a.emit(0x39); chk16(H, L, 0xD000)
    # all passed
    a.emit(0x31); a.dw(0xF380)
    a.emit(0x2A); a.dw(0xE004); a.emit(0x23, 0x22); a.dw(0xE004)
    a.emit(0x2A); a.dw(0xE002); a.emit(0x23, 0x22); a.dw(0xE002)
    a.emit(0xC3); a.dw('main')
    a.label('sub1'); a.emit(0xC5, 0xCD); a.dw('sub2'); a.emit(0xC1, 0xC9)
    a.label('sub2'); a.emit(0x21); a.dw(0); a.emit(0x39)
    a.emit(0x7D, 0xE6, 0x0F, 0xFE, 0x0A, 0xC2); a.dw('fail')   # SP = D000h - 6
    a.emit(0xC9)
    a.label('done'); a.emit(0x76, 0x18); a.rel('done')
    a.label('fail'); a.emit(0x31); a.dw(0xF380); a.emit(0x3E, 0xEE, 0x32); a.dw(0xE001)
    a.emit(0x3E, 8, 0xD3, 0x99, 0x3E, 0x87, 0xD3, 0x99)
    a.emit(0xC3); a.dw('done')
    a.label('tab1')
    for v in (0x1234, 0x5678, 0x9ABC, 0xA5C1, 0x4321, 0x8765): a.dw(v)
    a.label('tab2')
    for v in (0x3011, 0x2222, 0x3000, 0xC0DE): a.dw(v)
    a.label('tab4')
    for k in range(32): a.dw(0x0301 + 0x0107 * k)
    code = a.finalize()
    assert len(code) < 8191
    rom = bytearray([0xFF] * (16 * 8192))
    rom[:len(code)] = code
    rom[0x1FFF] = 0x34                               # 5FFFh
    rom[1 * 8192] = 0xEE                             # (bank 1: what follows bank 0 in the file)
    rom[5 * 8192:5 * 8192 + 3] = bytes([0x12, 0xEF, 0xCD])   # 6000h-6002h
    rom[5 * 8192 + 0x1FFF] = 0x78                    # 7FFFh
    rom[6 * 8192:6 * 8192 + 3] = bytes([0x56, 0x1E, 0x0F])   # 8000h-8002h
    return bytes(rom)


def build_ascii16():
    """128 KiB (8 x 16 KiB) ASCII16 MegaROM: 8000h-BFFFh switched at 7000h
    from code at 4000h, every bank checked, then a bank a frame shown."""
    a = Z80Asm(0x4000)
    a.emit(0x41, 0x42)
    a.dw('start')
    a.dw(0); a.dw(0); a.dw(0)
    a.emit(0, 0, 0, 0, 0, 0)

    a.label('start')
    a.emit(0xF3)                    # di
    a.emit(0x31); a.dw(0xF380)      # ld sp, 0xF380
    # page 2 on the cartridge's slot, as page 1 (RSLREG, ENASLT)
    a.emit(0xCD); a.dw(0x0138)
    a.emit(0x0F); a.emit(0x0F)
    a.emit(0xE6, 0x03)
    a.emit(0x26, 0x80)
    a.emit(0xCD); a.dw(0x0024)
    a.emit(0x3E, 0x01)
    a.emit(0xCD); a.dw(CHGMOD)
    # (77FFh writes: the heuristic's ASCII16 mark)
    for v in (1, 2, 3):
        a.emit(0x3E, v); a.emit(0x32); a.dw(0x77FF)
    # D = 1..7: bank D at 8000h; [8000h] == A0h ^ 2D, [BFFFh] == 50h + 2D + 1
    a.emit(0x16, 0x01)
    a.label('bank_loop')
    a.emit(0x7A); a.emit(0x32); a.dw(0x7000)
    a.emit(0x7A); a.emit(0x87); a.emit(0xEE, 0xA0); a.emit(0x47)   # ld a,d; add a,a; xor A0h; ld b,a
    a.emit(0x3A); a.dw(0x8000); a.emit(0xB8)
    a.emit(0xC2); a.dw('fail')
    a.emit(0x7A); a.emit(0x87); a.emit(0xC6, 0x51); a.emit(0x47)   # ld a,d; add a,a; add a,51h
    a.emit(0x3A); a.dw(0xBFFF); a.emit(0xB8)
    a.emit(0xC2); a.dw('fail')
    a.emit(0x7A); a.emit(0x32); a.dw(0xE000)
    a.emit(0x14)
    a.emit(0x7A); a.emit(0xFE, 8)
    a.emit(0x20); a.rel('bank_loop')
    a.emit(0x3E, 0xAA); a.emit(0x32); a.dw(0xE001)
    # then: each frame, bank (E002h & 7) at 8000h, its [8000h] to VRAM 1800h + (E002h & 1Fh)
    a.emit(0xFB)
    a.label('frame')
    a.emit(0x76)                    # halt
    a.emit(0x3A); a.dw(0xE002); a.emit(0x3C); a.emit(0x32); a.dw(0xE002)
    a.emit(0x4F)                    # ld c, a
    a.emit(0xE6, 0x07); a.emit(0x32); a.dw(0x7000)
    a.emit(0x79); a.emit(0xE6, 0x1F); a.emit(0x6F); a.emit(0x26, 0x18)   # hl = 1800h + (c & 1Fh)
    a.emit(0x3A); a.dw(0x8000)
    a.emit(0xCD); a.dw(0x004D)      # WRTVRM
    a.emit(0x3A); a.dw(0xBFFF); a.emit(0x32); a.dw(0xE003)
    a.emit(0x18); a.rel('frame')

    a.label('fail')
    a.emit(0x06, 0x08); a.emit(0x0E, 0x07); a.emit(0xCD); a.dw(WRTVDP)
    a.emit(0x3E, 0xEE); a.emit(0x32); a.dw(0xE001)
    a.label('fail_loop')
    a.emit(0x76)
    a.emit(0x18); a.rel('fail_loop')

    code = a.finalize()
    assert len(code) <= 8192
    rom = bytearray([0xFF] * (16 * 8192))
    rom[:len(code)] = code
    for k in range(2, 16):
        base = k * 8192
        rom[base + 0x0000] = 0xA0 ^ k
        rom[base + 0x1FFF] = 0x50 + k
    return bytes(rom)


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ('plain', 'mega', 'scc', 'boundary', 'lowram', 'ascii16', 'lowsp', 'anysp'):
        sys.stderr.write("usage: mkmsxtest.py <plain|mega|scc|boundary|lowram|ascii16|lowsp|anysp> <out.mx1>\n")
        sys.exit(1)
    if sys.argv[1] == 'plain':
        data = build_plain()
    elif sys.argv[1] == 'mega':
        data = build_mega()
    elif sys.argv[1] == 'scc':
        data = build_scc()
    elif sys.argv[1] == "boundary":
        data = build_boundary()
    elif sys.argv[1] == "ascii16":
        data = build_ascii16()
    elif sys.argv[1] == "lowsp":
        data = build_lowsp()
    elif sys.argv[1] == "anysp":
        data = build_anysp()
    else:
        data = build_lowram()
    with open(sys.argv[2], 'wb') as f:
        f.write(data)
    print(f"wrote {sys.argv[2]} ({len(data)} bytes, mode={sys.argv[1]})")


if __name__ == '__main__':
    main()
