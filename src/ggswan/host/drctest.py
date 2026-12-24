#!/usr/bin/env python3
"""Differential test of the Z80 -> x86 recompiler.

Each test sets up a random machine state, translates the block at PC,
runs the generated x86 code in Unicorn (16-bit real mode, the same memory
layout as on the WonderSwan) and compares the result with the interpreter.

usage: drctest.py libdrctest.so [tests] [seed] [--rom file.gg --trace N]
  [--need: with the exits that build only the flags read after them
   (patch 524): F is compared in those flags, and for the others the
   interpreter is run on from the exit's address twice, with them as they
   are and all turned over: the two runs must be the same in everything
   but F, and in F too in the end. The ROM around the blocks is made of
   instructions then, not of random bytes.]
  [--scan N: flags_need alone, at N random addresses, checked the same way]
  [--loops: four blocks in ten end with a conditional jump or a DJNZ back
   to their start; with --need too]
  [--ix: IX and IY within 140 bytes of the ends of the work RAM, of its
   mirror and of the mapper's registers in 85 states of 100, and a third
   of the instructions with DD or FD (patch 528: with the window of the
   direct (IX+d) 40h too long, 133 failing blocks of 4,000 this way and 2
   of 3,000 without); with --need too]
  [--mapw: every block is up to four instructions on registers alone and
   then LD (nn),BC, DE, HL or A with nn from FFFBh to FFFFh, the mapper's
   registers, where the translated block ends (patch 529: BC and DE). A
   block that got there is judged, the mapper's registers too, and for BC
   and DE that R went on by 2 as in the interpreter; without this option
   a block that writes the mapper is not judged]
  [--psgq: the translator with the PSG's queue on (OUT (n),A to ports
   40h-7Fh, and from patch 530 OUT (C),r with C there: the byte goes into
   st.psg_q, not through the helper). Every block is LD C,n, OUT (C),r,
   OUT (n),A and instructions on registers; three times in ten the queue
   starts a few bytes from full. Judged too: the bytes sent to the PSG,
   in order - what the queue held, then the block's - and the other
   ports' port and byte, in order. (Without the option what a block
   sends to the ports is not compared.)]
"""
import collections, ctypes, random, struct, sys
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_CODE, UcError
from unicorn.x86_const import *

lib = ctypes.CDLL(sys.argv[1])
N = int(sys.argv[2]) if len(sys.argv) > 2 else 2000
SEED = int(sys.argv[3]) if len(sys.argv) > 3 else 1
VERBOSE = '-v' in sys.argv
ONLY = int(sys.argv[sys.argv.index('--only') + 1]) if '--only' in sys.argv else None
NEED = '--need' in sys.argv
SCAN = int(sys.argv[sys.argv.index('--scan') + 1]) if '--scan' in sys.argv else 0
LOOPS = '--loops' in sys.argv
IXEDGE = '--ix' in sys.argv
MAPW = '--mapw' in sys.argv
PSGQ = '--psgq' in sys.argv
mapw_at = None   # (--mapw: the address after the write, its kind, R before the block)

class Z80(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint8) for n in
                "a f c b e d l h a_ f_ c_ b_ e_ d_ l_ h_ ixl ixh iyl iyh".split()] + \
               [("sp", ctypes.c_uint16), ("pc", ctypes.c_uint16)] + \
               [(n, ctypes.c_uint8) for n in "i r iff1 iff2 im halted ei_pending irq".split()] + \
               [("cycles", ctypes.c_int32)]
class St(ctypes.Structure):
    _fields_ = [("segtab", ctypes.c_uint16 * 8), ("cycles", ctypes.c_int16),
                ("op", ctypes.c_uint8), ("val", ctypes.c_uint8), ("arg", ctypes.c_uint16),
                ("resume", ctypes.c_uint16), ("reason", ctypes.c_uint8), ("pad", ctypes.c_uint8),
                ("link", ctypes.c_uint16), ("keys", ctypes.c_uint8 * 4), ("table_seg", ctypes.c_uint16),
                ("nolink", ctypes.c_uint8), ("pad2", ctypes.c_uint8)]
class Res(ctypes.Structure):
    _fields_ = [("length", ctypes.c_uint16), ("z80_instr", ctypes.c_uint16), ("z80_end", ctypes.c_uint16),
                ("entry", ctypes.c_uint16)]

lib.t_z80.restype = ctypes.POINTER(Z80)
lib.t_st.restype = ctypes.POINTER(St)
z = lib.t_z80().contents
st = lib.t_st().contents
# (the state block's start, what St describes, goes to the x86 machine and
# back; with --psgq all of it: the queue is further on)
ST_SIZE = lib.t_st_size() if PSGQ else ctypes.sizeof(St)
if PSGQ:
    ctypes.c_int.in_dll(lib, "t_psg_split").value = 1
    lib.t_out_at.restype = ctypes.c_uint32
psg_pre = []   # (--psgq: the bytes the queue held before the block)
def out_logs():
    return ([lib.t_psg_at(i) for i in range(lib.t_psg_count())],
            [lib.t_out_at(i) for i in range(lib.t_out_count())])
ROM = (ctypes.c_uint8 * (512 * 1024)).in_dll(lib, "rom")
RAM = (ctypes.c_uint8 * 0x2000).in_dll(lib, "ram")
CRAM = (ctypes.c_uint8 * 0x8000).in_dll(lib, "cart_ram")
MAPPER = (ctypes.c_uint8 * 4).in_dll(lib, "mapper")
lib.t_init()

Z80_ADDR, ST_ADDR = 0xC000, 0xC100
RAM_IRAM = 0x8000
RAM_DELTA = RAM_IRAM - 0xC000
CODE_SEG, EXIT_OFF, HELPER_OFF, CODE_OFF = 0x8000, 0x0000, 0x0010, 0x0100
WIN = {0: 0x2000, 1: 0x3000, 2: 0x1000}   # slot -> window segment

iram = ctypes.create_string_buffer(0x10000)
uc = Uc(UC_ARCH_X86, UC_MODE_16)
iram_addr = ctypes.addressof(iram)
uc.mem_map_ptr(0x00000, 0x10000, 7, iram_addr)
uc.mem_map_ptr(0x100000, 0x10000, 7, iram_addr)   # 1 MiB wrap-around
uc.mem_map(0x10000, 0x30000)                         # RAM, ROM0, ROM1 windows
uc.mem_map(CODE_SEG << 4, 0x10000)

def z80_off(name):
    return getattr(Z80, name).offset

def map_windows():
    segtab = []
    for slot in range(3):
        if slot == 2 and MAPPER[0] & 8:
            page = (MAPPER[0] >> 2) & 1
            uc.mem_write(0x10000, bytes(CRAM) + bytes(0x8000))
            seg = 0x1000 + page * 0x400 - 0x800
        else:
            bank = MAPPER[1 + slot] % 32
            base = (bank >> 2) * 0x10000
            uc.mem_write(WIN[slot] << 4, bytes(ROM[base:base + 0x10000]))
            seg = WIN[slot] + (bank & 3) * 0x400 - slot * 0x400
        segtab += [seg & 0xFFFF] * 2
    segtab.append((RAM_IRAM - 0xC000) // 16 & 0xFFFF)
    segtab.append((RAM_IRAM - 0xE000) // 16 & 0xFFFF)
    return segtab

def load_uc_from_lib():
    """Copy registers, RAM and the z80/state blocks into the x86 machine."""
    uc.reg_write(UC_X86_REG_AX, z.a | z.f << 8)
    uc.reg_write(UC_X86_REG_CX, z.c | z.b << 8)
    uc.reg_write(UC_X86_REG_DX, z.e | z.d << 8)
    uc.reg_write(UC_X86_REG_BX, z.l | z.h << 8)
    uc.reg_write(UC_X86_REG_BP, z.sp)
    ctypes.memmove(iram_addr + RAM_IRAM, RAM, 0x2000)
    ctypes.memmove(iram_addr + Z80_ADDR, ctypes.addressof(z), ctypes.sizeof(Z80))
    segtab = map_windows()
    for i, s in enumerate(segtab):
        st.segtab[i] = s
    ctypes.memmove(iram_addr + ST_ADDR, ctypes.addressof(st), ST_SIZE)

def store_lib_from_uc():
    ctypes.memmove(ctypes.addressof(z), iram_addr + Z80_ADDR, ctypes.sizeof(Z80))
    ctypes.memmove(ctypes.addressof(st), iram_addr + ST_ADDR, ST_SIZE)
    ax = uc.reg_read(UC_X86_REG_AX); cx = uc.reg_read(UC_X86_REG_CX)
    dx = uc.reg_read(UC_X86_REG_DX); bx = uc.reg_read(UC_X86_REG_BX)
    z.a, z.f = ax & 255, ax >> 8
    z.c, z.b = cx & 255, cx >> 8
    z.e, z.d = dx & 255, dx >> 8
    z.l, z.h = bx & 255, bx >> 8
    z.sp = uc.reg_read(UC_X86_REG_BP)
    ctypes.memmove(RAM, iram_addr + RAM_IRAM, 0x2000)

helper_calls = [0]
def hook(uc_, address, size, user):
    if address == (CODE_SEG << 4) + HELPER_OFF:
        helper_calls[0] += 1
        store_lib_from_uc()
        lib.t_helper()
        load_uc_from_lib()   # (the x86 stack is untouched: ret follows)

uc.hook_add(UC_HOOK_CODE, hook, begin=(CODE_SEG << 4) + HELPER_OFF, end=(CODE_SEG << 4) + HELPER_OFF)
uc.mem_write(CODE_SEG << 4, b'\xF4' + bytes(15) + b'\xC3')

class Snapshot:
    def __init__(self):
        self.z = bytes(z) if False else ctypes.string_at(ctypes.addressof(z), ctypes.sizeof(Z80))
        self.ram = bytes(RAM); self.cram = bytes(CRAM); self.mapper = bytes(MAPPER)
    def restore(self):
        ctypes.memmove(ctypes.addressof(z), self.z, len(self.z))
        ctypes.memmove(RAM, self.ram, 0x2000); ctypes.memmove(CRAM, self.cram, 0x8000)
        ctypes.memmove(MAPPER, self.mapper, 4)

def state():
    return dict(a=z.a, f=z.f & 0xD7, bc=z.b << 8 | z.c, de=z.d << 8 | z.e, hl=z.h << 8 | z.l,
                sp=z.sp, ix=z.ixh << 8 | z.ixl, iy=z.iyh << 8 | z.iyl, pc=z.pc,
                af_=z.a_ << 8 | (z.f_ & 0xD7), bc_=z.b_ << 8 | z.c_, de_=z.d_ << 8 | z.e_,
                hl_=z.h_ << 8 | z.l_, iff=z.iff1, ram=bytes(RAM), mapper=bytes(MAPPER),
                cram=bytes(CRAM))

out = (ctypes.c_uint8 * 0x4000)()
res = Res()
BUDGET = 400

# --need: the flags an exit left as they were are not read

DEAD_STEPS = 64   # (flags_need looks at 12 instructions)
dead_stats = collections.Counter()
def regs():
    return (z.a, z.b, z.c, z.d, z.e, z.h, z.l, z.sp, z.pc, z.ixl, z.ixh, z.iyl, z.iyh,
            z.a_, z.f_ & 0xD7, z.b_, z.c_, z.d_, z.e_, z.h_, z.l_, z.iff1, z.halted)
def dead_run(snap, pc, flip):
    snap.restore()
    z.pc = pc
    z.f = (z.f & 0xD7) ^ flip
    lib.t_out_reset()
    tr = []
    for _ in range(DEAD_STEPS):
        op0 = lib.t_peek(z.pc)
        lib.t_step()
        # (bits 3 and 5 of F: 0, as the recompiler leaves them - here
        # whether the instruction changed F or not, the two runs alike)
        if op0 not in (0xF1, 0x08):
            z.f &= 0xD7
        tr.append(regs())
    return tr, z.f & 0xD7, bytes(RAM), bytes(CRAM), bytes(MAPPER), lib.t_out_sum()
def dead_check(pc, need):
    """The interpreter from pc, from the state the library is in: with F
    as it is and with the flags not in need turned over. None: the same."""
    dead = 0xD7 & ~need
    dead_stats['exits'] += 1
    dead_stats['flags left of 6'] += bin(dead).count('1')
    if not dead:
        return None
    dead_stats['exits with flags left'] += 1
    snap = Snapshot()
    a = dead_run(snap, pc, 0)
    b = dead_run(snap, pc, dead)
    snap.restore()
    if a[4] != snap.mapper:
        dead_stats['not judged (the mapper was written)'] += 1
        return None
    if a == b:
        return None
    for i in range(DEAD_STEPS):
        if a[0][i] != b[0][i]:
            return "flags %02X not built at %04X, but read: instruction %d after it differs" % (dead, pc, i + 1)
    if a[1] != b[1]:
        return "flags %02X not built at %04X: F still differs %d instructions later (%02X/%02X)" % (dead, pc, DEAD_STEPS, a[1], b[1])
    return "flags %02X not built at %04X, but read: memory or ports differ" % (dead, pc)

def run_case(pc):
    """Returns None if the block was not translated, else a list of diffs."""
    snap = Snapshot()
    ok = lib.t_translate(Z80_ADDR, ST_ADDR, EXIT_OFF, HELPER_OFF, ctypes.c_int16(RAM_DELTA),
                         pc, out, CODE_OFF, 0x3000, ctypes.byref(res))
    if not ok:
        return None, None
    code = bytes(out[:res.length])
    uc.mem_write((CODE_SEG << 4) + CODE_OFF, code)
    uc.ctl_flush_tb()   # Unicorn caches translated x86 code
    st.cycles = BUDGET
    z.pc = pc
    if PSGQ:
        lib.t_out_reset()
        lib.t_psg_preload(len(psg_pre), psg_pre[0] if psg_pre else 0)
    load_uc_from_lib()
    uc.reg_write(UC_X86_REG_DS, 0); uc.reg_write(UC_X86_REG_SS, 0)
    uc.reg_write(UC_X86_REG_ES, 0x5555)
    uc.reg_write(UC_X86_REG_SP, 0x7F00)
    uc.reg_write(UC_X86_REG_CS, CODE_SEG)
    try:
        uc.emu_start((CODE_SEG << 4) + CODE_OFF, (CODE_SEG << 4) + EXIT_OFF, count=200000)
    except UcError as e:
        return ["x86 crash: %s at %05X" % (e, uc.reg_read(UC_X86_REG_EIP))], code
    store_lib_from_uc()
    used = BUDGET - st.cycles
    drc = state()
    drc_r = z.r
    if PSGQ:
        lib.t_psg_drain()   # (what is left in the queue: the frame's end)
        drc_psg, drc_out = out_logs()
        lib.t_out_reset()
    # reference: the interpreter from the same state
    snap.restore()
    z.pc = pc
    c = 0
    steps = 0
    ld_a_r = False
    while True:
        f0, op0 = z.f, lib.t_peek(z.pc)
        if op0 == 0xED and lib.t_peek((z.pc + 1) & 0xFFFF) == 0x5F:
            ld_a_r = True
        c += lib.t_step()
        # the recompiler leaves the undocumented bits 3 and 5 of F at 0
        if z.f != f0 and op0 not in (0xF1, 0x08):
            z.f &= 0xD7
        steps += 1
        if not (0xC002 <= z.sp <= 0xE000):
            return ["skip"], code   # the stack left work RAM: not supported
        if z.pc == drc['pc'] and c >= used:
            break
        if c > used + 100 or steps > 500000:
            break
    ref = state()
    # (LD A,R in the run - a block that goes on into the bytes after it:
    # translated code does not count R, and takes the cycles left into it
    # there. Not judged.)
    if ld_a_r:
        return ["ld a,r"], code
    # (a write to the mapper in the run: the plugin's runtime leaves the
    # block there - drc_rt.c, remapped - and this test's helper does not:
    # the block's code would go on where the interpreter runs another
    # bank's. Not judged.)
    if ref['mapper'] != snap.mapper or drc['mapper'] != snap.mapper:
        # (--mapw: the block ended at the write, nothing of it ran after)
        if not (mapw_at and drc['pc'] == mapw_at[0]):
            return ["mapper"], code
    diffs = []
    if PSGQ:
        ref_psg, ref_out = out_logs()
        ref_psg = psg_pre + ref_psg
        if drc_psg != ref_psg:
            diffs.append("PSG bytes drc=%s ref=%s" % (bytes(drc_psg[-12:]).hex(), bytes(ref_psg[-12:]).hex()))
        if drc_out != ref_out:
            diffs.append("ports drc=%s ref=%s" % (' '.join('%04X' % v for v in drc_out[-6:]), ' '.join('%04X' % v for v in ref_out[-6:])))
    if mapw_at and drc['pc'] == mapw_at[0] and mapw_at[1] in ('bc', 'de'):
        want = (mapw_at[2] & 0x80) | ((mapw_at[2] + 2) & 0x7F)
        if drc_r != want:
            diffs.append("r drc=%s, the interpreter's two fetches=%s" % (hex(drc_r), hex(want)))
    if NEED:
        # F: the flags the exit taken builds; then, for each address the
        # block's end knows of, that the others are not read from there
        need = lib.t_exit_need(drc['pc'])
        if not (drc['f'] ^ ref['f']) & need:
            drc['f'] = ref['f']
        for k in range(2):
            t = lib.t_exit_pc(k)
            if t != 0xFFFF:
                d = dead_check(t, lib.t_exit_need(t))
                if d:
                    diffs.append(d)
    for k in drc:
        if drc[k] != ref[k]:
            if k in ('ram', 'cram'):
                # ignore the undocumented flag bits 3 and 5 (PUSH AF)
                d = [i for i in range(len(drc[k])) if (drc[k][i] ^ ref[k][i]) & 0xD7]
                if d:
                    diffs.append("%s[%d bytes, first %04X: %02X/%02X]" % (k, len(d), d[0], drc[k][d[0]], ref[k][d[0]]))
            else:
                diffs.append("%s drc=%s ref=%s" % (k, hex(drc[k]) if isinstance(drc[k], int) else drc[k],
                                                   hex(ref[k]) if isinstance(ref[k], int) else ref[k]))
    # (a wait loop - the block back at its start with nothing changed - ends
    # the run at once, the cycles all taken: the interpreter's turns end
    # a few cycles past that)
    if c != used and not (used == BUDGET and drc['pc'] == pc and 0 < c - used < 60):
        diffs.append("cycles drc=%d ref=%d" % (used, c))
    return diffs, code

# --- random code -----------------------------------------------------------

SP_OPS = ([0xF9], [0x31], [0xED, 0x7B], [0xDD, 0xF9], [0xFD, 0xF9])
def rnd_instr():
    # (the recompiler assumes the stack is in work RAM: no LD SP,x here)
    while True:
        i = rnd_instr1()
        if not any(i[:len(p)] == p for p in SP_OPS):
            return i

def rnd_instr1():
    r = random.random()
    b = lambda: random.randrange(256)
    if IXEDGE and random.random() < 0.30: r = 0.99   # (the DD and FD ones)
    if r < 0.35: return [random.randrange(0x40, 0xC0)] if True else []
    if r < 0.55:
        op = random.choice([0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,
                            0x11,0x12,0x13,0x14,0x15,0x16,0x17,0x19,0x1A,0x1B,0x1C,0x1D,0x1E,0x1F,
                            0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x29,0x2A,0x2B,0x2C,0x2D,0x2E,0x2F,
                            0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x39,0x3A,0x3B,0x3C,0x3D,0x3E,0x3F])
        n = {0x01:2,0x11:2,0x21:2,0x31:2,0x22:2,0x2A:2,0x32:2,0x3A:2,0x06:1,0x0E:1,0x16:1,0x1E:1,
             0x26:1,0x2E:1,0x36:1,0x3E:1}.get(op, 0)
        if op in (0x22, 0x2A, 0x32, 0x3A):   # addresses: mostly RAM
            a = random.choice([random.randrange(0xC000, 0xE000), random.randrange(0, 0x10000)])
            return [op, a & 255, a >> 8]
        return [op] + [b() for _ in range(n)]
    if r < 0.65:
        op = random.choice([0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,0xC5,0xD5,0xE5,0xF5,0xC1,0xD1,0xE1,0xF1,
                            0xD9,0xEB,0xE3,0xF9,0xD3,0xDB,0xF3])
        n = 1 if op in (0xC6,0xCE,0xD6,0xDE,0xE6,0xEE,0xF6,0xFE,0xD3,0xDB) else 0
        return [op] + [b() for _ in range(n)]
    if r < 0.78: return [0xCB, b()]
    if r < 0.85:
        return [0xED, random.choice([0x44, 0x43, 0x4B, 0x53, 0x5B, 0x73, 0x7B, 0x42, 0x52, 0x4A, 0x5A, 0x62, 0x6A, 0x72, 0x7A,
                                     0xA0, 0xA3, 0xA8, 0xAB, 0xB0, 0xA1, 0xA9, 0xB1, 0xB9, 0x47, 0x57, 0x41, 0x49, 0x51, 0x59, 0x61, 0x69, 0x79, 0x78, 0x56]), 0xC0 + random.randrange(32), b()]
    pre = random.choice([0xDD, 0xFD])
    r2 = random.random()
    if r2 < 0.25: return [pre, 0xCB, b(), random.choice([0x46, 0x4E, 0x7E, 0xC6, 0x86, 0xFE, 0xBE, 0x06, 0x16])]
    if r2 < 0.45:
        # IXH/IXL (IYH/IYL): LD r,IXh, LD IXh,r, ALU A,IXh, INC/DEC/LD n
        hop = random.choice([0x44, 0x45, 0x4C, 0x4D, 0x54, 0x55, 0x5C, 0x5D, 0x7C, 0x7D,
                             0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6C, 0x6D, 0x6F,
                             0x84, 0x85, 0x8C, 0x8D, 0x94, 0x95, 0x9C, 0x9D, 0xA4, 0xA5, 0xAC, 0xAD,
                             0xB4, 0xB5, 0xBC, 0xBD, 0x24, 0x25, 0x2C, 0x2D, 0x26, 0x2E])
        return [pre, hop] + ([b()] if hop in (0x26, 0x2E) else [])
    op = random.choice([0x21, 0x2A, 0x22, 0x23, 0x2B, 0x09, 0x19, 0x29, 0x39, 0xE5, 0xE1, 0xE3, 0xF9,
                        0x36, 0x46, 0x4E, 0x56, 0x5E, 0x66, 0x6E, 0x7E, 0x70, 0x71, 0x72, 0x73, 0x74,
                        0x75, 0x77, 0x86, 0x8E, 0x96, 0x9E, 0xA6, 0xAE, 0xB6, 0xBE, 0x34, 0x35])
    if op in (0x21,): return [pre, op, b(), b()]
    if op in (0x2A, 0x22):
        a = random.choice([random.randrange(0xC000, 0xE000), random.randrange(0, 0x10000)])
        return [pre, op, a & 255, a >> 8]
    if op == 0x36: return [pre, op, b(), b()]
    if op in (0x09, 0x19, 0x29, 0x39, 0x23, 0x2B, 0xE5, 0xE1, 0xE3, 0xF9): return [pre, op]
    return [pre, op, b()]

def rnd_reg_instr():
    # (--mapw: registers alone, nothing read or written in memory)
    r = random.random()
    b = lambda: random.randrange(256)
    r8 = [0, 1, 2, 3, 4, 5, 7]
    if r < 0.4: return [0x40 | random.choice(r8) << 3 | random.choice(r8)]      # LD r,r'
    if r < 0.7: return [0x80 | random.randrange(8) << 3 | random.choice(r8)]    # ADD..CP r
    if r < 0.8: return [random.choice([0x04, 0x05]) | random.choice(r8) << 3]   # INC r, DEC r
    if r < 0.9: return [0x06 | random.choice(r8) << 3, b()]                     # LD r,n
    return [random.choice([0x01, 0x11, 0x21]), b(), b()]                        # LD rr,nn

def rnd_psgq_instr():
    # (--psgq: the ports, the PSG's four times in ten, and their ends)
    r = random.random()
    port = lambda: random.choice([random.randrange(0x40, 0x80), random.randrange(0x40, 0x80), random.randrange(256),
                                  0x3F, 0x40, 0x7F, 0x80, 0xBE,
                                  # (patch 532: the ends of the ports with nothing behind them)
                                  0x05, 0x06, 0x07, 0xBF, 0xC0, 0xFF])
    if r < 0.22: return [0x0E, port()]                                               # LD C,n
    if r < 0.60: return [0xED, random.choice([0x41, 0x49, 0x51, 0x59, 0x61, 0x69, 0x79])]   # OUT (C),r
    if r < 0.80: return [0xD3, port()]                                               # OUT (n),A
    return rnd_reg_instr()

def rnd_end():
    b = lambda: random.randrange(256)
    r = random.random()
    if r < 0.15: return [random.choice([0x20, 0x28, 0x30, 0x38, 0x18, 0x10]), random.choice([0xFE, 0xFC, b()])]
    if r < 0.30: return [random.choice([0xC2, 0xCA, 0xD2, 0xDA, 0xE2, 0xEA, 0xF2, 0xFA, 0xC3, 0xC4, 0xCC, 0xCD, 0xD4, 0xDC, 0xF4, 0xFC]), b(), b()]
    if r < 0.40: return [random.choice([0xC0, 0xC8, 0xD0, 0xD8, 0xE0, 0xE8, 0xF0, 0xF8, 0xC9, 0xE9, 0xC7, 0xFF])]
    if r < 0.45: return [0xDD, 0xE9]
    return []

def setup_random():
    random_bytes = random.getrandbits(8 * 0x2000).to_bytes(0x2000, 'little')
    ctypes.memmove(RAM, random_bytes, 0x2000)
    MAPPER[0] = random.choice([0, 0, 0, 8, 12]); MAPPER[1] = 0
    MAPPER[2] = random.randrange(32); MAPPER[3] = random.randrange(32)
    RAM[0x1FFC:0x2000] = list(MAPPER)
    for k in "a f c b e d l h a_ f_ c_ b_ e_ d_ l_ h_ ixl ixh iyl iyh".split():
        setattr(z, k, random.randrange(256))
    # (bits 3 and 5 of F: 0, as the translated code leaves them after an
    # instruction that writes a flag - the interpreter's are cleared here
    # when F changes, and an instruction that leaves F's value as it was
    # with them set would pass them on to a PUSH AF)
    z.f &= 0xD7; z.f_ &= 0xD7
    # pointers mostly into RAM, so that memory operations do something
    for hi in ("h", "ixh", "iyh", "b", "d"):
        if random.random() < 0.7: setattr(z, hi, random.randrange(0xC0, 0xE0))
    z.sp = random.randrange(0xC100, 0xDF00)
    if IXEDGE:
        for lo, hi in (("ixl", "ixh"), ("iyl", "iyh")):
            if random.random() < 0.85:
                v = (random.choice([0xC000, 0xC000, 0xE000, 0xE000, 0xDFFF, 0xBFFF, 0x0000, 0xFFFC, 0xDF80, 0xC080])
                     + random.randrange(-140, 141)) & 0xFFFF
                setattr(z, lo, v & 255); setattr(z, hi, v >> 8)
    z.iff1 = z.iff2 = 0; z.halted = 0; z.ei_pending = 0; z.irq = 0; z.im = 1
    st.cycles = BUDGET

def dump(pc, code, x86, diffs):
    from capstone import Cs, CS_ARCH_X86, CS_MODE_16
    print("pc %04X  code %s" % (pc, ' '.join('%02X' % v for v in code)))
    print("   z80 bytes:", " ".join("%02X" % lib.t_peek(pc + i) for i in range(24)))
    if x86:
        for ins in Cs(CS_ARCH_X86, CS_MODE_16).disasm(x86, CODE_OFF):
            print("   %04X  %-24s %s %s" % (ins.address, ins.bytes.hex(), ins.mnemonic, ins.op_str))
    print("diffs:", diffs)

def rnd_soup(n, ld_a_r):
    """n bytes of instructions (--need, --scan: what the blocks' exits go
    to is code, with its jumps, calls and returns). ld_a_r: LD A,R among
    them (not for the blocks: the recompiler's R is not the
    interpreter's)."""
    b = bytearray()
    while len(b) < n:
        r = random.random()
        if r < 0.80: b += bytes(rnd_instr1())
        elif r < 0.83: b += bytes([0xED, random.choice([0x67, 0x6F, 0x5F if ld_a_r else 0x57, 0x57, 0x44, 0xA1, 0xA9])])
        elif r < 0.86: b += bytes([random.choice([0x27, 0x2F, 0x37, 0x3F, 0x08, 0x07, 0x17, 0xF5, 0xF1, 0xFB])])
        else: b += bytes(rnd_end())
    return b[:n]

def rnd_call(pc, put):
    """At pc: a few instructions that leave the flags alone, then a CALL to
    a routine in the same slot that moves the stack about and returns -
    with the stack as it found it or not (flags_need comes back from a
    routine only in the first case)."""
    b = lambda: random.randrange(256)
    quiet = lambda: random.choice([[0x00], [0x78], [0x41], [0x06, b()], [0x3E, b()], [0x03], [0x13], [0x23],
                                   [0x21, b(), 0xC8], [0xEB], [0xD9], [0x0B]])
    code = []
    for _ in range(random.randrange(3)): code += quiet()
    sub = (pc & 0xC000) + random.randrange(0x400, 0x3F00)
    code += [random.choice([0xCD, 0xCD, 0xCD, 0xCC, 0xD4]), sub & 255, sub >> 8]
    put(pc, code)
    body = []
    for _ in range(random.randrange(5)):
        r = random.random()
        if r < 0.35: body += quiet()
        elif r < 0.55: body += [random.choice([0xC5, 0xD5, 0xE5, 0xF5]), random.choice([0xC1, 0xD1, 0xE1])]   # PUSH, POP
        elif r < 0.65: body += [random.choice([0xC5, 0xD5, 0xE5])]            # PUSH alone
        elif r < 0.78: body += [random.choice([0xC1, 0xD1, 0xE1])]            # POP alone
        elif r < 0.84: body += [0xE3]                                         # EX (SP),HL
        elif r < 0.90: body += [random.choice([0x33, 0x3B])]                  # INC SP, DEC SP
        elif r < 0.95: body += [0xDD, random.choice([0xE5, 0xE1, 0xE3])]      # PUSH IX, POP IX, EX (SP),IX
        else: body += [random.choice([0xB7, 0x3C, 0x09, 0x37])]               # OR A, INC A, ADD HL,BC, SCF
    body += [random.choice([0xC9, 0xC9, 0xC9, 0xC8, 0xD0])]                   # RET, RET Z, RET NC
    put(sub, body)

def scan_main():
    """flags_need at random addresses of a ROM of instructions; every other
    time at a CALL written there, to a routine written too (rnd_call)."""
    # flags_need's table of the instructions it takes without decode():
    # every first byte, and every byte after CB, against decode()
    lib.t_init()
    MAPPER[0] = MAPPER[1] = 0
    bad = []
    for b in range(256):
        for c in (range(256) if b == 0xCB else (0x34,)):
            ROM[0x1000] = b; ROM[0x1001] = c; ROM[0x1002] = 0x12
            r = lib.t_quick(0x1000)
            if r: bad.append('%02X%s: %d' % (b, ' %02X' % c if b == 0xCB else '', r))
    print("the table of flags_need against decode(): %d bytes differ%s" % (len(bad), ' (' + ', '.join(bad[:12]) + ')' if bad else ''))
    rom = rnd_soup(len(ROM), 1)
    ctypes.memmove(ROM, bytes(rom), len(rom))
    fails = []
    hist = collections.Counter()
    for t in range(SCAN):
        lib.t_init()
        setup_random()
        slot = random.randrange(3)
        MAPPER[0] = 0; RAM[0x1FFC] = 0
        pc = slot * 0x4000 + random.randrange(0x400, 0x3F00)
        was = []
        if t & 1:
            def put(a, code):
                base = (MAPPER[1 + slot] if slot else 0) * 0x4000 + (a & 0x3FFF)
                for i, v in enumerate(code):
                    was.append((base + i, ROM[base + i]))
                    ROM[base + i] = v
            rnd_call(pc, put)
        need = lib.t_flags_need(pc, pc)
        hist[need] += 1
        d = dead_check(pc, need)
        if d:
            fails.append((t, d))
        for a, v in reversed(was):   # (the ROM as it was)
            ROM[a] = v
    print("addresses %d, failing %d" % (SCAN, len(fails)))
    for k, v in sorted(dead_stats.items()):
        print("  %s: %d" % (k, v))
    print("  flags read (S Z H P N C):", ', '.join("%s %d" % (''.join(c for c, m in zip("SZHPNC", (0x80, 0x40, 0x10, 0x04, 0x02, 0x01)) if k & m) or 'none', v)
                                                for k, v in hist.most_common(8)))
    for t, d in fails[:25]:
        print("  #%-5d %s" % (t, d))

def main():
    global mapw_at
    PSG_Q = lib.t_psg_q() if PSGQ else 0
    random.seed(SEED)
    if SCAN:
        return scan_main()
    if NEED:
        rom = rnd_soup(len(ROM), 0)
        ctypes.c_int.in_dll(lib, "t_flag_need").value = 1
    else:
        rom = bytearray(random.getrandbits(8 * len(ROM)).to_bytes(len(ROM), 'little'))
    ctypes.memmove(ROM, bytes(rom), len(rom))
    fails = {}
    untranslated = 0
    skipped = 0
    mapped = 0
    ldar = 0
    for t in range(N):
        lib.t_init()
        setup_random()
        slot = random.randrange(3)
        pc = slot * 0x4000 + random.randrange(0x400, 0x3F00)
        code = []
        mapw_at = None
        if PSGQ:
            for _ in range(random.randrange(1, 12)):
                code += rnd_psgq_instr()
            n0 = (PSG_Q - random.randrange(1, 6)) if random.random() < 0.3 else random.randrange(0, 4)
            v0 = random.randrange(256)
            psg_pre[:] = [(v0 + i) & 255 for i in range(n0)]
            code += rnd_end()
        elif MAPW:
            for _ in range(random.randrange(0, 5)):
                code += rnd_reg_instr()
            kind = random.choice(('bc', 'de', 'hl', 'a'))
            nn = random.randrange(0xFFFC if kind == 'a' else 0xFFFB, 0x10000)
            code += {'bc': [0xED, 0x43], 'de': [0xED, 0x53], 'hl': [0x22], 'a': [0x32]}[kind] + [nn & 255, nn >> 8]
            mapw_at = ((pc + len(code)) & 0xFFFF, kind, z.r)
            code += rnd_end()
        else:
            for _ in range(random.randrange(1, 10)):
                code += rnd_instr()
            if LOOPS and random.random() < 0.4 and len(code) < 100:
                if random.random() < 0.7:
                    code += [random.choice([0x20, 0x28, 0x30, 0x38, 0x10, 0x10]), (-(len(code) + 2)) & 0xFF]
                else:
                    code += [random.choice([0xC2, 0xCA, 0xD2, 0xDA, 0xE2, 0xEA, 0xF2, 0xFA]), pc & 255, pc >> 8]
            else:
                code += rnd_end()
        # write the code into the ROM bank / cart RAM that is mapped there
        if slot == 2 and MAPPER[0] & 8:
            base = ((MAPPER[0] >> 2) & 1) * 0x4000 + (pc & 0x3FFF)
            for i, v in enumerate(code): CRAM[(base + i) & 0x7FFF] = v
        else:
            bank = MAPPER[1 + slot] if slot else 0
            base = bank * 0x4000 + (pc & 0x3FFF)
            for i, v in enumerate(code): ROM[base + i] = v
        if ONLY is not None and t != ONLY:
            continue
        diffs, x86 = run_case(pc)
        if ONLY is not None:
            dump(pc, code, x86, diffs)
        if diffs is None:
            untranslated += 1
            continue
        if diffs == ["skip"]:
            skipped += 1
            continue
        if diffs == ["mapper"]:
            mapped += 1
            continue
        if diffs == ["ld a,r"]:
            ldar += 1
            continue
        if diffs:
            key = ' '.join('%02X' % v for v in code[:12])
            fails[key] = (diffs, pc, t)
            if VERBOSE and len(fails) <= 5:
                print("FAIL", key, diffs, "pc %04X" % pc)
                print("   x86:", x86.hex())
    print("tests %d, not translated %d, skipped (stack outside RAM) %d, not judged (the mapper written) %d, failing %d"
          % (N, untranslated, skipped, mapped, len(fails)))
    if ldar:
        print("  not judged (LD A,R in the run): %d" % ldar)
    for k, v in sorted(dead_stats.items()):
        print("  %s: %d" % (k, v))
    for k, (d, pc, t) in list(fails.items())[:25]:
        print("  #%-5d %-40s %s" % (t, k, '; '.join(d)))

main()
