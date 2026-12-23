#!/usr/bin/env python3
"""zxtiletest.py - zxswan's tile of a cell of the Spectrum's picture
(zx_video.inc), run as compiled against the same in Python: the whole
tile (zx_cell), and the whole picture's (zx_cell_sq, patch 514: the
cell's lines 0, 1, 2, 4, 5 and 6 as the tile's first six rows, line 6
again in the other two).

    zxtiletest.py build/zxswan.elf [rounds, 4000 if not given] [seed]

Each round fills the internal RAM and the Spectrum's memory at random,
picks a cell, its FLASH phase and the kind of tile, and calls its
function. After it the internal RAM - the tile and everything else - must be as the
Python makes it, the registers the function must keep as they were. Says
how many rounds were, and stops at the first that differs."""
import sys, random
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *

f = ELFFile(open(sys.argv[1], 'rb'))
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 4000
rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 514)
syms = {}
for y in f.get_section_by_name('.symtab').iter_symbols():
    syms.setdefault(y.name, y['st_value'] & 0xFFFFF)
uc = Uc(UC_ARCH_X86, UC_MODE_16)
uc.mem_map(0, 0x100000)
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        uc.mem_write(s['sh_addr'] & 0xFFFFF, s.data())
ENTRY = (syms['zx_cell'], syms['zx_cell_sq'])
HLT, MEM, ATTR, TILES, STACK = 0xE0000, 0x10000, 0xEC00, 0x4000, 0xD7F0
ZX, FLASH, ZX_MEM = syms['zx'] & 0xFFFF, (syms['zx'] & 0xFFFF) + 12, syms['zx_mem'] & 0xFFFF
uc.mem_write(HLT, b'\xF4')

def attr_table():
    # zx_attr_init: the planes of an attribute's PAPER, and of its INK xor its PAPER
    out = bytearray()
    for a in range(128):
        b = 8 if a & 0x40 else 0
        ink, paper = (a & 7) | b, ((a >> 3) & 7) | b
        pl = lambda c, lo, hi: (0x00FF if c & lo else 0) | (0xFF00 if c & hi else 0)
        p01, p23, i01, i23 = pl(paper, 1, 2), pl(paper, 4, 8), pl(ink, 1, 2), pl(ink, 4, 8)
        for w in (p01, p01 ^ i01, p23, p23 ^ i23): out += w.to_bytes(2, 'little')
    return bytes(out)
TABLE = attr_table()

def model(iram, mem, cell, flash, sq):
    out = bytearray(iram)
    row, col = cell >> 5, cell & 31
    at = mem[0x5800 + cell]
    if (at & 0x80) and flash:
        at = (at & 0x40) | ((at & 7) << 3) | ((at >> 3) & 7)
    t = (at & 0x7F) * 8
    p01, x01, p23, x23 = (int.from_bytes(TABLE[t + 2 * i:t + 2 * i + 2], 'little') for i in range(4))
    src = 0x4000 | ((row & 0x18) << 8) | ((row & 7) << 5) | col
    lines = (0, 1, 2, 4, 5, 6, 6, 6) if sq else range(8)
    a = TILES + 32 * cell
    for r, y in enumerate(lines):
        bb = mem[src + 256 * y] * 0x0101
        out[a + 4 * r:a + 4 * r + 4] = (p01 ^ (bb & x01)).to_bytes(2, 'little') + (p23 ^ (bb & x23)).to_bytes(2, 'little')
    return out

kinds = [0, 0]
for n in range(rounds):
    iram = bytearray(rnd.randbytes(0x10000))
    mem = bytearray(rnd.randbytes(0x10000))
    cell = rnd.randrange(768)
    # (FLASH cells more often than a random byte gives)
    if rnd.random() < 0.3: mem[0x5800 + cell] |= 0x80
    flash, sq = rnd.random() < 0.5, rnd.random() < 0.6
    iram[ATTR:ATTR + len(TABLE)] = TABLE
    iram[FLASH] = int(flash)
    iram[ZX_MEM:ZX_MEM + 4] = (0).to_bytes(2, 'little') + (MEM >> 4).to_bytes(2, 'little')
    # the stack: a far return to the HLT
    iram[STACK:STACK + 4] = (0).to_bytes(2, 'little') + (HLT >> 4).to_bytes(2, 'little')
    want = model(iram, mem, cell, flash, sq)
    uc.mem_write(0, bytes(iram)); uc.mem_write(MEM, bytes(mem))
    keep = {UC_X86_REG_SI: rnd.randrange(65536), UC_X86_REG_DI: rnd.randrange(65536), UC_X86_REG_BP: rnd.randrange(65536),
            UC_X86_REG_DS: 0, UC_X86_REG_ES: rnd.randrange(0x2000, 0xE000), UC_X86_REG_SS: 0, UC_X86_REG_SP: STACK}
    for r, v in keep.items(): uc.reg_write(r, v)
    uc.reg_write(UC_X86_REG_AX, cell)
    for r in (UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX): uc.reg_write(r, rnd.randrange(65536))
    uc.reg_write(UC_X86_REG_EFLAGS, 0x002)
    uc.reg_write(UC_X86_REG_CS, ENTRY[sq] >> 4)
    uc.emu_start(ENTRY[sq], HLT, count=100000)
    if uc.reg_read(UC_X86_REG_CS) != HLT >> 4 or uc.reg_read(UC_X86_REG_IP) != 0: raise SystemExit('round %d: it did not return' % n)
    keep[UC_X86_REG_SP] = STACK + 4
    for r, v in keep.items():
        if uc.reg_read(r) != v: raise SystemExit('round %d: a register it must keep came back changed (%d: %04X, was %04X)' % (n, r, uc.reg_read(r), v))
    got = bytearray(uc.mem_read(0, 0x10000))
    # (the function's own stack and its three words kept in memory are its to write)
    for a, b in ((STACK - 0x40, STACK + 4),):
        got[a:b] = want[a:b]
    for name in ('zx_p23.', 'zx_x23.', 'zx_seg.'):
        for k, v in syms.items():
            if k.startswith(name) and not k.endswith(('!', '&')): got[v & 0xFFFF:(v & 0xFFFF) + 2] = want[v & 0xFFFF:(v & 0xFFFF) + 2]
    if got != want:
        d = [i for i in range(0x10000) if got[i] != want[i]]
        a = TILES + 32 * cell
        print('round %d differs: cell %d (row %d, column %d), attribute %02X, FLASH phase %d, the whole picture %d; %d bytes, the first at %04X (the tile is at %04X)' % (
            n, cell, cell >> 5, cell & 31, mem[0x5800 + cell], flash, sq, len(d), d[0], a))
        print('   the tile:   %s' % bytes(got[a:a + 32]).hex(' ', 4))
        print('   the Python: %s' % bytes(want[a:a + 32]).hex(' ', 4))
        raise SystemExit(1)
    kinds[sq] += 1
print('%d rounds (%d whole tiles, %d of the whole picture): the same' % (rounds, kinds[0], kinds[1]))
