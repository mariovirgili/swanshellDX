#!/usr/bin/env python3
"""benchmodel.py: ggswan's long bench (ws/drc_rt.c: X3 (X down) held as a
Game Gear game starts; its lines in /NILESWAN/BENCH.TXT) as the simulator's
two ways of counting cycles give it, next to what the console took.

The tests are read from ws/drc_rt.c (the lines T("NAME", es, copies, bytes))
and each loop is built as drc_rt_bench_full builds it and run by Unicorn,
every instruction given to
  - v30mz_timer.py (wsrun.py with WSRUN_HW=1): the prefetch queue and the
    bus shared by code and data, and
  - cost_hw (wsrun.py with WSRUN_HW=old, gbrun.py with GBRUN_HW=1)
as wsrun.py gives it to them. Both tell a jump taken by the address the next
instruction is at, and the bench's jumps go to the next instruction: here
the flags say whether one was taken.

Printed: for each test the cycles of one body - (the loop's cycles a turn
less the loop's own, the test EMPTY) / copies - by the console, by each
model, and the model's as a share of the console's.

usage: benchmodel.py [BENCH.TXT] [-t turns] [-o]
       -t: turns of each loop run here (40; MIX, whose way depends on what
           it counts, is run for all of the console's turns)
       -o: tell v30mz_timer.py which words are at odd addresses (wsrun.py
           does not: it cannot from the instruction alone)
"""
import os, re, struct, sys
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_CODE
from unicorn.x86_const import *
import capstone

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import v30mz_timer

# wsrun.py's cost_hw and what it needs, taken from its source (wsrun.py runs
# a plugin when it is imported)
_src = open(os.path.join(HERE, 'wsrun.py')).read()
_ns = {'os': os}
exec(_src[_src.index('STR_CYC = '):_src.index('def cost(code):')], _ns)
cost_hw = _ns['cost_hw']

args = [a for a in sys.argv[1:]]
TURNS = 40
ODD = False
FILE = None
while args:
    a = args.pop(0)
    if a == '-t': TURNS = int(args.pop(0))
    elif a == '-o': ODD = True
    else: FILE = a

def tests():
    c = open(os.path.join(HERE, '..', 'ws', 'drc_rt.c')).read()
    h = open(os.path.join(HERE, '..', 'ws', 'drc_rt.h')).read()
    n = int(re.search(r'#define DRC_BENCH_N (\d+)', h).group(1))
    code_seg = int(re.findall(r'#define DRC_CODE_SEG (0x[0-9A-Fa-f]+)u', h)[-1], 16)   # (ggswan's: the last one)
    out = []
    for m in re.finditer(r'^\s*T\("(\w+)",\s*(\d+),\s*(\d+),\s*([0-9A-Fa-fx,\s]+)\)', c, re.M):
        body = bytes(int(x, 16) for x in m.group(4).replace(' ', '').split(',') if x)
        out.append((m.group(1), int(m.group(2)), int(m.group(3)), body))
    return out, n, code_seg

BASE = 0xE400
SCRATCH = 0xE7C0
def build(es_seg, copies, body, n):
    p = bytes([0x50, 0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x06, 0xB8, es_seg & 255, es_seg >> 8, 0x8E, 0xC0,
               0xBB, 0xE0, 0xE7, 0xBE, 0xE0, 0xE7, 0xBF, 0xC0, 0xE7, 0xBD, 0xE0, 0xE7, 0x31, 0xC0, 0x31, 0xD2,
               0xFC, 0x90, 0xB9, n & 255, n >> 8])
    loop = len(p)
    p += body * copies
    p += bytes([0x49, 0x74, 0x03])
    rel = (loop - (len(p) + 3)) & 0xFFFF
    p += bytes([0xE9, rel & 255, rel >> 8, 0x07, 0x5D, 0x5F, 0x5E, 0x5A, 0x59, 0x5B, 0x58, 0xCB])
    assert len(p) <= SCRATCH - BASE, 'the loop runs into the scratch'
    return p, BASE + loop

# is a conditional jump taken, by the flags as it starts
def jcc_taken(op, fl, cx):
    cf, pf, zf, sf, of = fl & 1, fl >> 2 & 1, fl >> 6 & 1, fl >> 7 & 1, fl >> 11 & 1
    if op == 0xE3: return cx == 0
    t = (of, cf, zf, cf | zf, sf, pf, sf ^ of, zf | (sf ^ of))[(op >> 1) & 7]
    return bool(t) != bool(op & 1)

_md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
_md.detail = True
_owd = {}
def odd_word(uc, code):
    """does the instruction read or write a word at an odd address (its operands'; not the stack's own)"""
    d = _owd.get(code)
    if d is None:
        d = []
        if code[0] != 0x8D:
            for ins in _md.disasm(code, 0):
                for o in ins.operands:
                    if o.type == capstone.x86.X86_OP_MEM and o.size == 2:
                        d.append((ins.reg_name(o.mem.base) if o.mem.base else None,
                                  ins.reg_name(o.mem.index) if o.mem.index else None, o.mem.disp))
                break
        _owd[code] = d
    for b, x, disp in d:
        ea = disp
        if b: ea += uc.reg_read(globals()['UC_X86_REG_' + b.upper()])
        if x: ea += uc.reg_read(globals()['UC_X86_REG_' + x.upper()])
        if ea & 1: return True
    return False

def run(es_seg, copies, body, n):
    """the loop's cycles a turn by each model: (timer, cost_hw), from the start of the ninth turn to the start of the last"""
    code, loop = build(es_seg, copies, body, n)
    uc = Uc(UC_ARCH_X86, UC_MODE_16)
    uc.mem_map(0, 0x100000)
    uc.mem_write(BASE, code)
    uc.mem_write(0x100, b'\xF4')
    for r in (UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS):
        uc.reg_write(r, 0)
    uc.reg_write(UC_X86_REG_SP, 0x3000 - 4)
    uc.mem_write(0x3000 - 4, struct.pack('<HH', 0x100, 0))       # (the retf: to 0000:0100)
    T = v30mz_timer.V30MZTimer(rom_16bit=True, rom_wait=0, sram_wait=0, io_wait=0)
    st = {'t': 0.0, 'h': 0.0, 'jst': [0, 0, 0, 0], 'last': None, 'taken': False, 'turn': 0, 'mark': None, 'end': None}
    skip = min(8, max(1, n // 4))
    def h(uc, addr, size, ud):
        if addr == 0x100:
            uc.emu_stop(); return
        if addr == loop:
            if st['turn'] == skip: st['mark'] = (st['t'], st['h'])
            st['turn'] += 1
            st['end'] = (st['t'], st['h'])
        codeb = bytes(uc.mem_read(addr, size))
        cx = uc.reg_read(UC_X86_REG_CX)
        first = st['last'] != addr
        jst = st['jst']
        # (v30mz_timer.py)
        if st['taken']: T.expected_addr = None
        kw = {}
        if ODD and odd_word(uc, codeb): kw['data_odd'] = True
        c, ex = T.cost_m(codeb, cx, first, addr=addr, cs=0, ds=uc.reg_read(UC_X86_REG_DS),
                         es=uc.reg_read(UC_X86_REG_ES), ss=uc.reg_read(UC_X86_REG_SS), **kw)
        st['t'] += c
        # (cost_hw, as wsrun.py's h_code uses it)
        c, ex, fl = cost_hw(codeb, cx, first)
        if addr != jst[1] or st['taken']:
            if jst[0]: c += jst[0]
            if (jst[0] or jst[3]) and addr & 1: c += 1
        jst[0] = ex; jst[1] = addr + size; jst[2] = addr; jst[3] = fl
        st['h'] += c
        st['last'] = addr
        # (a jump to the next instruction: taken or not, for the next one)
        k = 0
        while k < len(codeb) and codeb[k] in (0x26, 0x2E, 0x36, 0x3E, 0xF2, 0xF3): k += 1
        op = codeb[k]
        st['taken'] = False
        if 0x70 <= op <= 0x7F or op == 0xE3:
            if size >= k + 2 and codeb[k + 1] == 0 and jcc_taken(op, uc.reg_read(UC_X86_REG_EFLAGS), cx):
                st['taken'] = True
        elif op == 0xEB and codeb[k + 1] == 0: st['taken'] = True
        elif op == 0xE9 and codeb[k + 1] == 0 and codeb[k + 2] == 0: st['taken'] = True
    uc.hook_add(UC_HOOK_CODE, h)
    uc.emu_start(BASE, 0x100, count=0)
    turns = n - 1 - skip
    return (st['end'][0] - st['mark'][0]) / turns, (st['end'][1] - st['mark'][1]) / turns

def main():
    tl, n_con, code_seg = tests()
    con = {}
    if FILE:
        for l in open(FILE, 'rb').read().decode('latin-1').replace('\r', '').split('\n'):
            p = l.split()
            if len(p) == 5 and p[4].isdigit(): con[p[0]] = int(p[4])
            elif len(p) == 3 and p[0] == 'bench' and p[1] == 'turns': n_con = int(p[2])
    seg = (0x0000, 0x1000, 0x2000, code_seg)
    res = []
    for name, es, copies, body in tl:
        n = n_con if name in ('MIX',) else TURNS
        t, h = run(seg[es], copies, body, n)
        res.append((name, es, copies, body, t, h))
    e_t, e_h = res[0][4], res[0][5]
    e_c = con.get('EMPTY', 0) * 256 / n_con if con else None
    print('the loop alone (EMPTY), cycles a turn: v30mz_timer %.2f, cost_hw %.2f%s' % (e_t, e_h, ', the console %.2f' % e_c if con else ''))
    print('%-7s %2s %3s %2s  %8s %8s %8s  %6s %6s   %s' % ('test', 'es', 'cp', 'by', 'console', 'timer', 'cost_hw', 't/con', 'h/con', 'lines here (timer, cost_hw)'))
    st, sh, sc, k = 0.0, 0.0, 0.0, 0
    for name, es, copies, body, t, h in res[1:]:
        bt, bh = (t - e_t) / copies, (h - e_h) / copies
        lt, lh = t * n_con / 256, h * n_con / 256
        if name in con:
            bc = (con[name] * 256 / n_con - e_c) / copies
            print('%-7s %2d %3d %2d  %8.2f %8.2f %8.2f  %5.0f%% %5.0f%%   %5.0f %5.0f (console %d)' % (
                name, es, copies, len(body), bc, bt, bh, 100 * bt / bc if bc else 0, 100 * bh / bc if bc else 0, lt, lh, con[name]))
            st += lt; sh += lh; sc += con[name]; k += 1
        else:
            print('%-7s %2d %3d %2d  %8s %8.2f %8.2f  %6s %6s   %5.0f %5.0f' % (name, es, copies, len(body), '-', bt, bh, '', '', lt, lh))
            st += lt; sh += lh
    if con and k:
        print('all the lines: the console %d, v30mz_timer %.0f (%.0f%%), cost_hw %.0f (%.0f%%)' % (sc, st, 100 * st / sc, sh, 100 * sh / sc))
    else:
        print('all the lines: v30mz_timer %.0f, cost_hw %.0f - %.0f and %.0f seconds on the console by them' % (st, sh, st * 256 / 3072000, sh * 256 / 3072000))

main()
