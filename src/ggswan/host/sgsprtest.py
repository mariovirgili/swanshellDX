#!/usr/bin/env python3
"""sgsprtest.py - the second pass of the sprites of sg_video.inc's plugins
(drc_asm.s, sg_spr_pass2_asm: the WS sprites of the TMS9918A's that have
their tiles), run as it is compiled against the same in Python.

    sgsprtest.py build/cvswan.elf [rounds, 3000 if not given] [seed]
    (also sgswan, sfswan, msxswan)

The routine has short ways for the sprites of 8x8 and of 16x16 that are
whole on the screen, with the whole picture too since patch 513 (a sprite
at the WS line of its line, y - ((y + 1) >> 2), the lower tiles of a
16x16 one 6 lines down), and one way for everything else, tile by tile.
The Python does every sprite that one way. Each round fills at random
what the routine is given - the sprites' places and kinds, the kinds'
empty tiles, the lines hidden, the table and how much of it is left - and
after it the WS table, the sprite it stopped at and where it stopped
writing must be the same, the registers it must keep as they were. Says
how many rounds and sprites were, and stops at the first that differs."""
import sys, random
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *

f = ELFFile(open(sys.argv[1], 'rb'))
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 3000
rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 513)
syms = {y.name: y['st_value'] & 0xFFFFF for y in f.get_section_by_name('.symtab').iter_symbols()}
uc = Uc(UC_ARCH_X86, UC_MODE_16)
uc.mem_map(0, 0x100000)
img = bytearray(0x100000)
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        a = s['sh_addr'] & 0xFFFFF
        uc.mem_write(a, s.data()); img[a:a + s['sh_size']] = s.data()
# the routine's segment and offset: those of a far call to it (it reads
# its tables of offsets through CS)
T = syms['sg_spr_pass2_asm']
far = {(img[a + 3] | img[a + 4] << 8, img[a + 1] | img[a + 2] << 8) for a in range(0x40000, 0xFFFF0)
       if img[a] == 0x9A and (((img[a + 3] | img[a + 4] << 8) << 4) + (img[a + 1] | img[a + 2] << 8)) & 0xFFFFF == T}
assert len(far) == 1, far
CS, IP = far.pop()
EMPTY = syms['sg_kind_empty'] & 0xFFFF
HLT = 0xE0000
uc.mem_write(HLT, b'\xF4')
# (free internal RAM for what the routine is given)
CTX, VISK, VISXY, HID, TABLE, STACK = 0xC000, 0xC040, 0xC080, 0xC100, 0xC200, 0xC7F0
KINDS = 40
OFF16 = [(0, 0), (0, 8), (8, 0), (8, 8)]
OFFMAG = [(0, 0), (8, 0), (0, 8), (8, 8), (0, 16), (8, 16), (0, 24), (8, 24),
          (16, 0), (24, 0), (16, 8), (24, 8), (16, 16), (24, 16), (16, 24), (24, 24)]

def s16(v): return v - 0x10000 if v & 0x8000 else v

def model(c):
    # .Lp2_general's way for every sprite
    out = bytearray(c['table'])
    s, end, idx = c['s'], c['end'], c['idx']
    big, mag, sq = c['flags'] & 1, c['flags'] & 2, c['flags'] & 4
    while idx < c['n_sat'] and s < end:
        k = c['vis_k'][idx]
        if k == 0xFE:
            idx += 1; continue
        if c['lim'] and c['hid'][idx]: break
        if k == 0xFF: break
        x, y = c['vis_xy'][idx]
        empty = c['empty'][k]
        if mag and big: tile, offs = k * 16, OFFMAG
        elif mag: tile, offs = k * 4, OFFMAG[:4]
        elif big: tile, offs = k * 4, OFF16
        else: tile, offs = k, OFF16[:1]
        for dx, dy in offs:
            e = empty & 1; empty >>= 1
            if not e and s < end:
                wx = x + dx
                if (wx + 7) & 0xFFFF < 231:
                    wy = y + dy
                    if sq: wy = wy - ((wy + 1) >> 2)
                    if (wy + 7) & 0xFFFF < 151:
                        out[s - TABLE:s - TABLE + 4] = bytes((tile & 0xFF, tile >> 8, wy & 0xFF, wx & 0xFF))
                        s += 4
            tile += 1
        idx += 1
    return out, idx, s

def coord(lo, hi, side):
    # (most of them whole on the screen, some at its edges, some anywhere)
    r = rnd.random()
    if r < 0.6: return rnd.randrange(0, hi - side + 1)
    if r < 0.8: return rnd.choice([lo, lo + 1, -1, 0, 1, hi - side - 1, hi - side, hi - side + 1, hi - 9, hi - 8, hi - 7, hi - 1])
    return rnd.randrange(lo, hi)

sprites = 0
for rnd_n in range(rounds):
    flags = rnd.choice([0, 1, 4, 5, 0, 1, 4, 5, 2, 3, 6, 7])
    side = (16 if flags & 1 else 8) * (2 if flags & 2 else 1)
    max_y = 192 if flags & 4 else 144
    n_sat = rnd.choice([0, 1, 4, 8, 16, 32, rnd.randrange(33)])
    c = {'flags': flags, 'n_sat': n_sat, 'idx': 0 if rnd.random() < 0.8 else rnd.randrange(n_sat + 1),
         'lim': rnd.random() < 0.3, 'vis_k': [], 'vis_xy': [], 'hid': [], 'empty': []}
    for i in range(32):
        r = rnd.random()
        c['vis_k'].append(0xFE if r < 0.08 else 0xFF if r < 0.10 else rnd.randrange(KINDS))
        c['vis_xy'].append((coord(1 - side, 224, side), coord(1 - side, max_y, side)))
        c['hid'].append(rnd.getrandbits(32) if rnd.random() < 0.05 else 0)
    for k in range(KINDS):
        r = rnd.random()
        c['empty'].append(0 if r < 0.5 else rnd.getrandbits(16) & rnd.getrandbits(16) if r < 0.9 else rnd.getrandbits(16))
    c['table'] = rnd.randbytes(512)
    c['end'] = TABLE + 512
    # (the table nearly full now and then: the last places)
    c['s'] = TABLE + 4 * (rnd.randrange(128) if rnd.random() < 0.7 else rnd.randrange(118, 129))
    want, want_idx, want_s = model(c)
    # the routine's
    ctx = bytearray(30)
    def ww(o, v): ctx[o] = v & 0xFF; ctx[o + 1] = v >> 8 & 0xFF
    ww(2, VISK); ww(4, VISXY); ww(6, HID); ww(8, c['s']); ww(10, c['end']); ww(14, side); ww(16, max_y)
    ctx[21] = int(c['lim']); ctx[22] = flags; ctx[23] = n_sat; ctx[24] = c['idx']; ctx[25] = KINDS
    uc.mem_write(CTX, bytes(ctx))
    uc.mem_write(VISK, bytes(c['vis_k']))
    uc.mem_write(VISXY, b''.join((x & 0xFFFF).to_bytes(2, 'little') + (y & 0xFFFF).to_bytes(2, 'little') for x, y in c['vis_xy']))
    uc.mem_write(HID, b''.join(h.to_bytes(4, 'little') for h in c['hid']))
    uc.mem_write(TABLE, c['table'])
    uc.mem_write(EMPTY, b''.join(e.to_bytes(2, 'little') for e in c['empty']))
    keep = {UC_X86_REG_BX: rnd.randrange(65536), UC_X86_REG_CX: rnd.randrange(65536), UC_X86_REG_SI: rnd.randrange(65536),
            UC_X86_REG_DI: rnd.randrange(65536), UC_X86_REG_BP: rnd.randrange(65536), UC_X86_REG_DS: 0,
            UC_X86_REG_ES: rnd.randrange(0x1000, 0xE000), UC_X86_REG_SS: 0, UC_X86_REG_SP: STACK}
    for r, v in keep.items(): uc.reg_write(r, v)
    uc.reg_write(UC_X86_REG_AX, CTX)
    uc.reg_write(UC_X86_REG_EFLAGS, 0x402 if rnd.random() < 0.5 else 0x002)     # (the direction flag as it comes)
    uc.mem_write(STACK, (0).to_bytes(2, 'little') + (HLT >> 4).to_bytes(2, 'little'))   # (a far return to the HLT)
    uc.reg_write(UC_X86_REG_CS, CS)
    uc.emu_start((CS << 4) + IP, HLT, count=200000)
    if uc.reg_read(UC_X86_REG_CS) != HLT >> 4 or uc.reg_read(UC_X86_REG_IP) != 0: raise SystemExit('round %d: it did not return' % rnd_n)
    keep[UC_X86_REG_SP] = STACK + 4
    for r, v in keep.items():
        if uc.reg_read(r) != v: raise SystemExit('round %d: a register it must keep came back changed (%d: %04X, was %04X)' % (rnd_n, r, uc.reg_read(r), v))
    got = bytes(uc.mem_read(TABLE, 512)); g = bytes(uc.mem_read(CTX, 30))
    got_idx, got_s = g[24], g[8] | g[9] << 8
    if got != want or got_idx != want_idx or got_s != want_s:
        print('round %d differs: flags %d (big %d, magnified %d, whole picture %d), %d sprites from %d, the table from place %d' % (
            rnd_n, flags, flags & 1, flags >> 1 & 1, flags >> 2 & 1, n_sat, c['idx'], (c['s'] - TABLE) // 4))
        print('  stopped at sprite %d (the Python: %d), place %d (the Python: %d)' % (got_idx, want_idx, (got_s - TABLE) // 4, (want_s - TABLE) // 4))
        for p in range(128):
            a, b = got[4 * p:4 * p + 4], want[4 * p:4 * p + 4]
            if a != b:
                print('  place %d: tile %d at x %d y %d, the Python: tile %d at x %d y %d' % (p, a[0] | a[1] << 8, a[3], a[2], b[0] | b[1] << 8, b[3], b[2]))
                break
        for i in range(c['idx'], n_sat):
            print('  sprite %d: kind %02X at x %d y %d, empty %04X, hidden %X' % (i, c['vis_k'][i], c['vis_xy'][i][0], c['vis_xy'][i][1],
                  c['empty'][c['vis_k'][i]] if c['vis_k'][i] < KINDS else 0, c['hid'][i]))
            if i >= got_idx + 1 and i >= want_idx + 1: break
        raise SystemExit(1)
    sprites += want_idx - c['idx']
print('%d rounds, %d sprites: the same' % (rounds, sprites))
