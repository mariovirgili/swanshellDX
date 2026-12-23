#!/usr/bin/env python3
"""sprsim.py - gbcswan's routines for the sprites' table (gb_asm.s:
gbv_spr_copies, gbv_spr_free, gbv_spr_hash, gbv_spr_twin, gbv_spr_forget,
gbv_pri_spr; patches 507 and 511), run as they are compiled against the C
loops they took the place of.

    sprsim.py build/gbcswan.elf [rounds, 2000 if not given] [seed]

Each round fills the internal RAM at random - the WS sprites' table, the
tiles and their copies' places and owners, the frame's list of scrolls and
windows, the priority bits - calls a routine in Unicorn and does the same
in Python, as gb_video.c's sprites() and pri_sprites() did it until patch
506 (gbv_spr_copies: sprites()'s loop up to the first sprite it has no
free place for). Then all of the internal RAM, the value returned and the
registers a function keeps must be the same. Says how many rounds were, and stops at
the first that differs."""
import sys, random
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *

f = ELFFile(open(sys.argv[1], 'rb'))
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 2000
rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 507)
syms = {y.name: y['st_value'] for y in f.get_section_by_name('.symtab').iter_symbols()}
uc = Uc(UC_ARCH_X86, UC_MODE_16)
uc.mem_map(0, 0x100000)
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        uc.mem_write(s['sh_addr'] & 0xFFFFF, s.data())
# (gb_map.h)
SLOT, TABLE, TILES, COPY, COPIES, HASH, RAW, BGPRI, FRONT = 0x2000, 0x2200, 0x4000, 434, 78, 0x3F50, 0xF800, 0x3C00, 0x27F0
OWNER = syms['gbv_spr_owner'] & 0xFFFF
SHOWN = syms['gbv_spr_shown'] & 0xFFFF
FULL = syms['gbv_spr_full'] & 0xFFFF
RAW_N = syms['gbv_raw_n'] & 0xFFFF
TAKEN = 0xD600          # (the stack's place in the plugin: taken is a local there)
HLT = 0xE0000
uc.mem_write(HLT, b'\xF4')

def call(name, ax, dx=0, cx=0):
    keep = {UC_X86_REG_SI: rnd.randrange(65536), UC_X86_REG_DI: rnd.randrange(65536), UC_X86_REG_BP: rnd.randrange(65536),
            UC_X86_REG_DS: 0, UC_X86_REG_ES: rnd.randrange(0x1000, 0xE000), UC_X86_REG_SS: 0, UC_X86_REG_SP: 0xD7F0}
    for r, v in keep.items(): uc.reg_write(r, v)
    uc.reg_write(UC_X86_REG_AX, ax); uc.reg_write(UC_X86_REG_DX, dx); uc.reg_write(UC_X86_REG_CX, cx)
    uc.reg_write(UC_X86_REG_BX, rnd.randrange(65536))
    uc.reg_write(UC_X86_REG_EFLAGS, 0x402 if rnd.random() < 0.5 else 0x002)     # (the direction flag as it comes)
    uc.mem_write(0xD7F0, (0).to_bytes(2, 'little') + (HLT >> 4).to_bytes(2, 'little'))   # (a far return to the HLT)
    a = syms[name] & 0xFFFFF
    uc.reg_write(UC_X86_REG_CS, 0xF000)
    uc.emu_start(a, HLT, count=200000)
    if uc.reg_read(UC_X86_REG_CS) != HLT >> 4 or uc.reg_read(UC_X86_REG_IP) != 0: raise SystemExit('%s did not return' % name)
    keep[UC_X86_REG_SP] = 0xD7F4
    for r, v in keep.items():
        if uc.reg_read(r) != v: raise SystemExit('%s: a register it must keep came back changed (%d: %04X, was %04X)' % (name, r, uc.reg_read(r), v))
    return uc.reg_read(UC_X86_REG_AX)

def w(m, a): return m[a] | m[a + 1] << 8
def ww(m, a, v): m[a] = v & 0xFF; m[a + 1] = v >> 8 & 0xFF
def tile(n): return TILES + 32 * n
def src_of(t): return tile(512 + (t & 0xFF) if t & 0x100 else t)
def same32(m, a, b): return all(m[a + 4 * r:a + 4 * r + 2] == m[b + 4 * r:b + 4 * r + 2] for r in range(8))

def fill():
    m = bytearray(rnd.randbytes(0x10000))
    # the copies: some the tile's own pattern, some that pattern in planes 0 and 1 only, some another
    for j in range(COPIES):
        t = rnd.randrange(512)
        ww(m, OWNER + 2 * j, t if rnd.random() < 0.9 else 0xFFFF)
        if rnd.random() < 0.85: m[SLOT + t] = j
        k = rnd.random()
        if k < 0.95:
            m[tile(COPY + j):tile(COPY + j) + 32] = m[src_of(t):src_of(t) + 32]
            if k < 0.45:
                for r in range(8): m[tile(COPY + j) + 4 * r + 2] ^= rnd.randrange(256)      # (planes 2 and 3 are not compared)
            elif k < 0.5: m[tile(COPY + j) + 4 * rnd.randrange(8) + rnd.randrange(2)] ^= 1 << rnd.randrange(8)
    for t in range(512):
        if rnd.random() < 0.1: m[SLOT + t] = rnd.choice((78, 79, 0xFF, rnd.randrange(256)))
    return m

def sprites(m, n, tiles=None):
    for i in range(n):
        t = rnd.choice(tiles) if tiles and rnd.random() < 0.9 else rnd.randrange(512)
        ww(m, TABLE + 4 * i, t | rnd.randrange(128) << 9)
        y = rnd.choice((rnd.randrange(256), rnd.randrange(144), rnd.randrange(144)))
        x = rnd.choice((rnd.randrange(256), 24 + rnd.randrange(168)))
        m[TABLE + 4 * i + 2] = y; m[TABLE + 4 * i + 3] = x

# --- the C loops, as they were (gb_video.c at patch 506)
def hash_c(m, a):
    h = 0
    for r in range(8): h = ((h << 3 | h >> 13) & 0xFFFF) ^ w(m, a + 4 * r)
    h ^= h >> 8
    return 0xFE if h & 0xFF == 0xFF else h & 0xFF
def copy32_c(m, dst, src):
    for r in range(8):
        m[dst + 4 * r:dst + 4 * r + 2] = m[src + 4 * r:src + 4 * r + 2]
        m[dst + 4 * r + 2] = m[dst + 4 * r + 3] = 0
def copies_c(m, s, n, dirty, taken):
    # (sprites(): up to the first sprite for which no place is free and off the screen - its other ways are not gone through here)
    on_screen = lambda j: m[SHOWN + (j >> 3)] & 1 << (j & 7) or m[FRONT + (j >> 3)] & 1 << (j & 7)
    for i in range(n):
        t = w(m, s) & 0x1FF
        j = m[SLOT + t]
        c = 0 if j < COPIES and w(m, OWNER + 2 * j) == t else COPIES
        if c < COPIES and not m[taken + (j >> 3)] & 1 << (j & 7):
            if not dirty or same32(m, tile(COPY + j), src_of(t)):
                m[taken + (j >> 3)] |= 1 << (j & 7)
            elif not on_screen(j):
                m[taken + (j >> 3)] |= 1 << (j & 7)
                copy32_c(m, tile(COPY + j), src_of(t))
                m[HASH + j] = 0xFF
            else:
                ww(m, OWNER + 2 * j, 0xFFFF)
                c = COPIES
        if c == COPIES:
            if m[FULL] & 1: return i
            j = free_c(m, t % COPIES, taken, 1)
            if j == COPIES:
                m[FULL] |= 1
                return i
            m[taken + (j >> 3)] |= 1 << (j & 7)
            ww(m, OWNER + 2 * j, t)
            m[SLOT + t] = j
            copy32_c(m, tile(COPY + j), src_of(t))
            m[HASH + j] = 0xFF
        ww(m, s, (w(m, s) & ~0x1FF) | (COPY + j))
        s += 4
    return n
def twin_c(m, src, h, late):
    for k in range(COPIES):
        if m[late + (k >> 3)] & 1 << (k & 7): continue
        q = tile(COPY + k)
        if m[HASH + k] == 0xFF: m[HASH + k] = hash_c(m, q)
        if m[HASH + k] == h and same32(m, q, src): return k
    return COPIES
def free_c(m, j, taken, shown):
    # (sprites()'s two loops: with the places on the screen, and without)
    busy = lambda j: m[taken + (j >> 3)] & 1 << (j & 7) or (shown and (m[SHOWN + (j >> 3)] & 1 << (j & 7) or m[FRONT + (j >> 3)] & 1 << (j & 7)))
    c = 0
    while c < COPIES and busy(j):
        j += 1
        if j == COPIES: j = 0
        c += 1
    return j if c < COPIES else COPIES
def forget_c(m, taken):
    for j in range(COPIES):
        if not m[taken + (j >> 3)] & 1 << (j & 7): ww(m, OWNER + 2 * j, 0xFFFF); m[HASH + j] = 0xFF
def pri_c(m, s, n, y0):
    raw_n = m[RAW_N]
    raw = lambda k: m[RAW + 8 * k:RAW + 8 * k + 8]       # line, lcdc, scx, scy, wy, wx
    k = 0; r = raw(0); to = raw(1)[0] if raw_n > 1 else 255
    for _ in range(n):
        s0, s1 = w(m, s), w(m, s + 2)
        s += 4
        y = (s1 + 4) & 0xFF
        if y0 and (y + 56) & 0xFF < (y0 + 56) & 0xFF: continue
        if not s0 & 0x2000: continue
        x = ((s1 >> 8) - 28) & 0xFF
        if x >= 160: x = 0 if x >= 208 else 159
        if y >= 144: y = 0 if y >= 200 else 143
        if y < r[0] or y >= to:
            k = 0
            while k + 1 < raw_n and raw(k + 1)[0] <= y: k += 1
            r = raw(k)
            to = raw(k + 1)[0] if k + 1 < raw_n else 255
        if not r[1] & 1: continue
        if r[1] & 0x20 and y >= r[4] and x + 7 >= r[5]:
            c = ((y - r[4]) & 0xFF) >> 3 << 5 | ((x + 7 - r[5]) & 0xFF) >> 3
            if r[1] & 0x40: c |= 0x400
        else:
            c = ((y + r[3]) & 0xFF) >> 3 << 5 | ((x + r[2]) & 0xFF) >> 3
            if r[1] & 0x08: c |= 0x400
        if m[BGPRI + ((c >> 3 & 0x7F) | (c & 0x400) >> 2)] & 1 << (c & 7): ww(m, s - 4, s0 & ~0x2000)

def run(name, m, model, ret, *regs):
    uc.mem_write(0, bytes(m))
    got = call(name, *regs)
    want = model()
    after = bytearray(uc.mem_read(0, 0x10000))
    after[0xD7C0:0xD800] = m[0xD7C0:0xD800]             # (the routine's own stack)
    if after != m:
        d = [a for a in range(0x10000) if after[a] != m[a]]
        raise SystemExit('%s: the memory differs at %04Xh (%d bytes): the routine %02Xh, the C loop %02Xh' % (name, d[0], len(d), after[d[0]], m[d[0]]))
    if ret and (got & 0xFF) != want: raise SystemExit('%s: returned %d, the C loop %d' % (name, got & 0xFF, want))

n_kept = n_stop = n_pri = n_free = n_twin = 0
for it in range(rounds):
    # gbv_spr_copies
    m = fill()
    n = rnd.choice((0, 1, rnd.randrange(81), rnd.randrange(81), 80))
    owned = [w(m, OWNER + 2 * j) for j in range(COPIES) if w(m, OWNER + 2 * j) < 512 and m[SLOT + w(m, OWNER + 2 * j)] == j]
    sprites(m, n, owned if rnd.random() < 0.8 else None)
    for a in range(TAKEN, TAKEN + 10): m[a] = rnd.choice((0, 0, rnd.randrange(256)))
    for base in (SHOWN, FRONT):
        k = rnd.random()
        for a in range(base, base + 10): m[a] = 0 if k < 0.3 else 0xFF if k < 0.4 else rnd.choice((0, 0, rnd.randrange(256), rnd.randrange(256) & rnd.randrange(256)))
    m[FULL] = rnd.choice((0, 0, 0, 0, 2, 1, 3))
    dirty = rnd.choice((0, 1, 1, rnd.randrange(256)))
    res = []
    def model(): res.append(copies_c(m, TABLE, n, dirty, TAKEN)); return res[0]
    run('gbv_spr_copies', m, model, True, TABLE, n | dirty << 8, TAKEN)
    n_kept += res[0]; n_stop += res[0] < n
    # gbv_spr_hash, gbv_spr_twin
    m = fill()
    src = src_of(rnd.randrange(512))
    if rnd.random() < 0.1: m[src:src + 32] = bytes(32) if rnd.random() < 0.5 else b'\xFF\x00\x55\xAA' * 8
    res = []
    def model(): res.append(hash_c(m, src)); return res[0]
    run('gbv_spr_hash', m, model, True, src)
    h = res[0]
    for k in range(COPIES):
        r = rnd.random()
        if r < 0.15: m[tile(COPY + k):tile(COPY + k) + 32] = m[src:src + 32]
        elif r < 0.25:
            m[tile(COPY + k):tile(COPY + k) + 32] = m[src:src + 32]
            m[tile(COPY + k) + 4 * rnd.randrange(8) + rnd.randrange(4)] ^= 1 << rnd.randrange(8)   # (planes 2 and 3 do not count)
        r = rnd.random()
        m[HASH + k] = 0xFF if r < 0.4 else hash_c(m, tile(COPY + k)) if r < 0.8 else h if r < 0.9 else rnd.randrange(255)
    r = rnd.random()
    if r < 0.8:
        # (few twins, or none)
        for k in range(COPIES):
            if same32(m, tile(COPY + k), src) and (r < 0.4 or rnd.random() < 0.8): m[tile(COPY + k) + 4 * rnd.randrange(8)] ^= 0x10
    for a in range(TAKEN, TAKEN + 10): m[a] = rnd.choice((0, 0, 0, 0xFF, rnd.randrange(256)))
    res = []
    def model(): res.append(twin_c(m, src, h, TAKEN)); return res[0]
    run('gbv_spr_twin', m, model, True, src, h, TAKEN)
    n_twin += res[0] < COPIES
    # gbv_spr_free
    m = fill()
    for base in (TAKEN, SHOWN, FRONT):
        k = rnd.random()
        for a in range(base, base + 10): m[a] = 0xFF if k < 0.25 else rnd.choice((0, 0xFF, 0xFF, rnd.randrange(256), rnd.randrange(256) | rnd.randrange(256)))
        if k < 0.15: m[base + rnd.randrange(10)] &= ~(1 << rnd.randrange(8)) & 0xFF
    j = rnd.randrange(COPIES); shown = rnd.choice((0, 1, rnd.randrange(256)))
    if rnd.random() < 0.25:
        # (one place free, at j, after it, before it - the last one looked at - or anywhere; or none)
        for base in (TAKEN, SHOWN, FRONT):
            for a in range(base, base + 10): m[a] = 0xFF
        f = (j + rnd.choice((0, 1, COPIES - 1, COPIES - 1, rnd.randrange(COPIES)))) % COPIES
        if rnd.random() < 0.8:
            for base in (TAKEN, SHOWN, FRONT): m[base + (f >> 3)] &= ~(1 << (f & 7)) & 0xFF
    res = []
    def model(): res.append(free_c(m, j, TAKEN, shown)); return res[0]
    run('gbv_spr_free', m, model, True, j, TAKEN, shown)
    n_free += res[0] < COPIES
    # gbv_spr_forget
    m = fill()
    for a in range(TAKEN, TAKEN + 10): m[a] = rnd.choice((0, 0, 0xFF, rnd.randrange(256)))
    run('gbv_spr_forget', m, lambda: forget_c(m, TAKEN), False, TAKEN)
    # gbv_pri_spr
    m = fill()
    raw_n = rnd.choice((1, 1, 2, 3, rnd.randrange(1, 9), rnd.randrange(1, 147)))
    m[RAW_N] = raw_n
    lines = sorted(rnd.randrange(144) for _ in range(raw_n))
    if rnd.random() < 0.7: lines[0] = 0
    if rnd.random() < 0.1: rnd.shuffle(lines)           # (not what the plugin makes: the same as the C all the same)
    for k in range(raw_n):
        m[RAW + 8 * k] = lines[k]
        m[RAW + 8 * k + 1] = rnd.randrange(256) | (1 if rnd.random() < 0.8 else 0)
        m[RAW + 8 * k + 4] = rnd.choice((rnd.randrange(256), rnd.randrange(144)))
        m[RAW + 8 * k + 5] = rnd.choice((rnd.randrange(256), rnd.randrange(167), 7))
    if rnd.random() < 0.3:
        for a in range(BGPRI, BGPRI + 512): m[a] = rnd.choice((0, 0, 0, 0xFF, rnd.randrange(256)))
    n = rnd.choice((0, 1, rnd.randrange(81), rnd.randrange(81), 80))
    sprites(m, n)
    y0 = rnd.choice((0, 0, rnd.randrange(144), rnd.randrange(144)))
    run('gbv_pri_spr', m, lambda: pri_c(m, TABLE, n, y0), False, TABLE, n | y0 << 8)
    n_pri += n
print('%d rounds, each routine the same as the C loop it replaces (gbv_spr_copies: %d sprites done, %d rounds stopped at a sprite for sprites(); gbv_spr_free: a place found in %d rounds; gbv_spr_twin: one found in %d; gbv_pri_spr: %d sprites)' % (rounds, n_kept, n_stop, n_free, n_twin, n_pri))
