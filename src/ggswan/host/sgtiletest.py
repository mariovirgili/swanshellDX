#!/usr/bin/env python3
"""sgtiletest.py - the tiles sg_video.inc's plugins make again when their
patterns or colors are written (sg_dirty_tiles_asm, Graphics I and II),
run as compiled against the same in Python, as sg_unit_tiles, sg_key_dirty
and sg_convert do it in C: whole tiles, and the tiles of the whole picture
(patch 513: the character's lines 0, 1, 2, 4, 5 and 6 as the first six
rows, the other two as they are).

    sgtiletest.py build/cvswan.elf [rounds, 2000 if not given] [seed]
    (also sgswan, sfswan, msxswan)

Each round fills the video RAM, the tiles and the slots at random, sets a
mode and its tables, marks some bytes written and calls the routine. After
it the tiles, the slots' keys and flags and the count of tiles made must
be the same. Says how many rounds and tiles were, and stops at the first
round that differs."""
import sys, random
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *

f = ELFFile(open(sys.argv[1], 'rb'))
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 2000
rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 513)
syms = {}
for y in f.get_section_by_name('.symtab').iter_symbols():
    syms.setdefault(y.name, y['st_value'] & 0xFFFFF)
uc = Uc(UC_ARCH_X86, UC_MODE_16)
uc.mem_map(0, 0x100000)
img = bytearray(0x100000)
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        a = s['sh_addr'] & 0xFFFFF
        uc.mem_write(a, s.data()); img[a:a + s['sh_size']] = s.data()
ENTRY = syms['sg_dirty_tiles_asm']
HLT = 0xE0000
# (sg_video.inc: the tables' bank at 1000h, the video RAM at 2000h:C000h)
NSLOT, NSLOT_LO, NONE, G1, G2 = 558, 352, 0xFFFF, 0, 1
PAGE, DIRTY, TAB, VR, STACK = 0xD900, 0xFA00, 0x10000, 0x2C000, 0xD800
OF, KEY, REF, FL, DONE = TAB, TAB + 0x0800, TAB + 0x1000, TAB + 0x2000, TAB + 0x2800
P4 = [img[syms['sg_plane4'] + 2 * i] | img[syms['sg_plane4'] + 2 * i + 1] << 8 for i in range(32)]
LO, HI = P4[0::2], P4[1::2]
def tile_at(s): return 0x5400 + 32 * s + (0x2600 if s >= NSLOT_LO else 0)
def near(n): return syms[n] & 0xFFFF

class St: pass
def model(c):
    # sg_unit_tiles(a), sg_unit_tiles(a + 8) of every unit written, in the pages the tables are in
    tiles = bytearray(c.iram[0x4000:0xC000])
    of, key, fl = list(c.of), list(c.key), list(c.fl)
    made = [0]
    def convert(s, k):
        rows = []
        if c.m == G2:
            for r in range(8):
                p = c.vr[c.pg + ((k & c.pmask) << 3) + r]; col = c.vr[c.ct + ((k & c.cmask) << 3) + r]
                pp = p * 0x0101
                rows.append(((pp & LO[col >> 4]) | (~pp & 0xFFFF & LO[col & 15]), (pp & HI[col >> 4]) | (~pp & 0xFFFF & HI[col & 15])))
        else:
            col = c.vr[(c.ct + ((k & 0xFF) >> 3)) & 0x3FFF]
            for r in range(8):
                pp = c.vr[((c.g1b + (k << 3)) & 0x3FFF) + r] * 0x0101
                rows.append(((pp & LO[col >> 4]) | (~pp & 0xFFFF & LO[col & 15]), (pp & HI[col >> 4]) | (~pp & 0xFFFF & HI[col & 15])))
        if c.sq: rows = [rows[i] for i in (0, 1, 2, 4, 5, 6, 6, 7)]
        a = tile_at(s) - 0x4000
        for r, (lo, hi) in enumerate(rows):
            tiles[a + 4 * r:a + 4 * r + 4] = lo.to_bytes(2, 'little') + hi.to_bytes(2, 'little')
    def key_dirty(k):
        s = of[k]
        if s == NONE or fl[s] & 2: return
        if not c.ref[s]:
            of[k] = NONE; key[s] = NONE
            return
        convert(s, k); fl[s] |= 2; made[0] += 1
    def unit(a):
        if c.m == G2:
            for base, mask in ((c.pg, c.pmask), (c.ct, c.cmask)):
                off = (a - base) & 0xFFFF
                if off < 0x1800:
                    ch = off >> 3
                    for t in (0, 0x100, 0x200):
                        k = ((ch & 0xFF) | t) & c.kmask
                        if (k & mask) == ch: key_dirty(k)
        else:
            off = (a - c.g1b) & 0xFFFF
            if off < 0x2000: key_dirty(off >> 3)
            off = (a - c.ct) & 0xFFFF
            if off < 32:
                for t in range(4):
                    if c.g1use[t]:
                        for k in range(off << 3, min((off << 3) + 64, 256)): key_dirty(k | t << 8)
    for a in sorted(c.written):
        unit(a); unit(a + 8)
    return tiles, of, key, [x & ~2 for x in fl], made[0]

tiles_n = 0
for n in range(rounds):
    c = St()
    c.m = rnd.choice([G1, G2]); c.sq = rnd.random() < 0.6
    c.iram = bytearray(rnd.randbytes(0x10000)); c.vr = rnd.randbytes(0x4000)
    c.g1use = [int(rnd.random() < 0.6) for _ in range(4)]
    if c.m == G2:
        c.pg = rnd.choice([0, 0x2000]); c.ct = 0x2000 - c.pg if rnd.random() < 0.9 else c.pg
        r3, r4 = rnd.choice([0x7F, 0x7F, 0x7F, 0x1F, 0x3F, 0x00]), rnd.choice([3, 3, 3, 1, 0])
        c.cmask = (r3 << 3) | 7; c.pmask = (r4 << 8) | (c.cmask & 0xFF)
        c.g1b = c.pg
    else:
        c.pg = rnd.randrange(8) << 11; c.ct = rnd.randrange(256) << 6
        c.pmask = c.cmask = 0x3FF
        c.g1b = c.pg & 0x2000
    c.kmask = c.pmask | c.cmask
    # the slots: some keys have one, shown or not
    c.of, c.key, c.ref, c.fl = [NONE] * 1024, [NONE] * NSLOT, [0] * NSLOT, [rnd.choice([0, 1, 4, 5]) for _ in range(NSLOT)]
    for s in rnd.sample(range(NSLOT), rnd.choice([20, 150, 500])):
        k = rnd.randrange(1024) & (c.kmask if c.m == G2 else 0x3FF)
        if c.of[k] != NONE: continue
        c.of[k] = s; c.key[s] = k; c.ref[s] = rnd.choice([0, 1, 1, 1, 3])
    # the bytes written: units of 16 - most of them a pattern or the colors of a key that has a slot, the others anywhere in the tables or out of them
    c.written = set()
    slotted = [k for k in range(1024) if c.of[k] != NONE]
    for _ in range(rnd.choice([1, 2, 4, 12])):
        if slotted and rnd.random() < 0.7:
            k = rnd.choice(slotted)
            if c.m == G2: c.written.add(rnd.choice([c.pg + ((k & c.pmask) << 3), c.ct + ((k & c.cmask) << 3)]) & 0x3FF0)
            else: c.written.add((c.g1b + (k << 3)) & 0x3FF0)
            continue
        base = rnd.choice([c.pg, c.ct, c.g1b, rnd.randrange(0x4000)])
        c.written.add((base + rnd.randrange(0x1800 if c.m == G2 else 0x800)) & 0x3FF0)
    if c.m == G1 and rnd.random() < 0.3: c.written.add((c.ct + rnd.choice([0, 16])) & 0x3FF0)
    # (the routine looks only in the pages of the mode's tables: the Python at every unit, so only those are marked)
    def in_tables(a):
        pa = a & ~0x1FF
        if c.m == G2: return ((pa - c.pg) & 0xFFFF) < 0x1800 or ((pa - c.ct) & 0xFFFF) < 0x1800
        return (((pa - c.g1b) & 0xFFFF) < 0x2000 and c.g1use[((pa - c.g1b) & 0xFFFF) >> 11]) or (a >> 9) == (c.ct >> 9)
    c.written = {a for a in c.written if in_tables(a)}
    for i in range(0x400): c.iram[DIRTY + i] = 0
    for i in range(32): c.iram[PAGE + i] = 0
    for a in c.written:
        c.iram[DIRTY + (a >> 4)] = 1; c.iram[PAGE + (a >> 9)] = 1
    def ww(o, v): c.iram[o] = v & 0xFF; c.iram[o + 1] = v >> 8 & 0xFF
    c.iram[near('sg_m')] = c.m; c.iram[near('sg_sq_t')] = int(c.sq)
    ww(near('sg_pg'), c.pg); ww(near('sg_ct'), c.ct); ww(near('sg_g1b'), c.g1b)
    ww(near('sg_pmask'), c.pmask); ww(near('sg_cmask'), c.cmask); ww(near('sg_kmask'), c.kmask); ww(near('sg_done_n'), 0)
    for t in range(4): c.iram[near('sg_g1use') + t] = c.g1use[t]
    for i in range(32): ww(near('sg_plane4') + 2 * i, P4[i])
    want_tiles, want_of, want_key, want_fl, want_made = model(c)
    uc.mem_write(0, bytes(c.iram))
    uc.mem_write(VR, c.vr)
    uc.mem_write(OF, b''.join(v.to_bytes(2, 'little') for v in c.of))
    uc.mem_write(KEY, b''.join(v.to_bytes(2, 'little') for v in c.key))
    uc.mem_write(REF, b''.join(v.to_bytes(2, 'little') for v in c.ref))
    uc.mem_write(FL, bytes(c.fl))
    uc.mem_write(HLT, b'\xF4')
    keep = {UC_X86_REG_BX: rnd.randrange(65536), UC_X86_REG_CX: rnd.randrange(65536), UC_X86_REG_DX: rnd.randrange(65536),
            UC_X86_REG_SI: rnd.randrange(65536), UC_X86_REG_DI: rnd.randrange(65536), UC_X86_REG_BP: rnd.randrange(65536),
            UC_X86_REG_DS: 0, UC_X86_REG_ES: rnd.randrange(0x1000, 0xE000), UC_X86_REG_SS: 0, UC_X86_REG_SP: STACK}
    for r, v in keep.items(): uc.reg_write(r, v)
    uc.reg_write(UC_X86_REG_EFLAGS, 0x402 if rnd.random() < 0.5 else 0x002)
    uc.mem_write(STACK, (0).to_bytes(2, 'little') + (HLT >> 4).to_bytes(2, 'little'))
    uc.reg_write(UC_X86_REG_CS, ENTRY >> 4)
    uc.emu_start(ENTRY, HLT, count=4000000)
    if uc.reg_read(UC_X86_REG_CS) != HLT >> 4 or uc.reg_read(UC_X86_REG_IP) != 0: raise SystemExit('round %d: it did not return' % n)
    keep[UC_X86_REG_SP] = STACK + 4
    for r, v in keep.items():
        if uc.reg_read(r) != v: raise SystemExit('round %d: a register it must keep came back changed (%d: %04X, was %04X)' % (n, r, uc.reg_read(r), v))
    got_tiles = bytes(uc.mem_read(0x4000, 0x8000))
    rd = lambda a, k: [int.from_bytes(uc.mem_read(a + 2 * i, 2), 'little') for i in range(k)]
    got_of, got_key, got_fl = rd(OF, 1024), rd(KEY, NSLOT), list(uc.mem_read(FL, NSLOT))
    got_made = int.from_bytes(uc.mem_read(near('sg_done_n'), 2), 'little')
    what = None
    if got_tiles != bytes(want_tiles):
        s = next(s for s in range(NSLOT) if got_tiles[tile_at(s) - 0x4000:tile_at(s) - 0x4000 + 32] != want_tiles[tile_at(s) - 0x4000:tile_at(s) - 0x4000 + 32]) \
            if any(got_tiles[tile_at(s) - 0x4000:tile_at(s) - 0x3FE0] != want_tiles[tile_at(s) - 0x4000:tile_at(s) - 0x3FE0] for s in range(NSLOT)) else None
        if s is None: what = 'bytes outside the slots\' tiles written'
        else:
            a = tile_at(s) - 0x4000
            what = 'the tile of slot %d (key %03X):\n   %s\n   the Python:\n   %s' % (s, c.key[s], got_tiles[a:a + 32].hex(' ', 4), bytes(want_tiles[a:a + 32]).hex(' ', 4))
    elif got_of != want_of: what = 'the keys\' slots'
    elif got_key != want_key: what = 'the slots\' keys'
    elif got_fl != want_fl: what = 'the slots\' flags'
    elif got_made != want_made: what = '%d tiles made, the Python %d' % (got_made, want_made)
    if what:
        print('round %d differs (Graphics %s, the whole picture %d, patterns %04X colors %04X, masks %03X %03X, %d units written): %s' % (
            n, 'II' if c.m == G2 else 'I', c.sq, c.pg, c.ct, c.pmask, c.cmask, len(c.written), what))
        raise SystemExit(1)
    tiles_n += want_made
print('%d rounds, %d tiles made: the same' % (rounds, tiles_n))
