#!/usr/bin/env python3
"""The V counter's routine of translated code (IN A,(7Eh): drc.c
drc_emit_vcnt_stub, placed by ws/drc_rt.c at STUB_VCNT in the first code
bank) run on its own in Unicorn from random states, against what it must
give:

  lines off or frame_given above 65,535: carry set, nothing changed;
  otherwise carry clear and AL = the V counter at the frame's position
  frame_given - (cycles + left_base): 0 before the frame's start, line 261
  at most, 6 less above line DAh (smsswan: above vcnt_max, DAh or EAh);
  AH, every other register and the variables as they were.

usage: vcnttest.py libdrcsys.so rom.gg [states [seed]]
       vcnttest.py libdrcsys_sms.so rom.sms [states [seed]]

The routine is looked for at 0640h (ggswan and smsswan: it reads line_pos
and started too, and takes the line from them inside the line last
started; the test keeps them as the plugin does, line_pos = started * 228)
and at 0BF8h (the other builds, and these two before). Where its variables
are is read from its own instructions, in the order it reads them.
"""
import sys, os, ctypes, random, re
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16
from unicorn.x86_const import *
from capstone import Cs, CS_ARCH_X86, CS_MODE_16

LIB, ROM = sys.argv[1], sys.argv[2]
N = int(sys.argv[3]) if len(sys.argv) > 3 else 20000
random.seed(int(sys.argv[4]) if len(sys.argv) > 4 else 1)
CODE_SEG, RET, STACK = 0x4000, 0xFFF0, 0xEFFC   # (as drcsys.py: the code banks, free internal RAM)

lib = ctypes.CDLL(os.path.abspath(LIB))
lib.sys_iram.restype = ctypes.c_void_p
lib.sys_psram.restype = ctypes.c_void_p
assert lib.sys_init(ROM.encode(), 1, 0)
uc = Uc(UC_ARCH_X86, UC_MODE_16)
uc.mem_map_ptr(0, 0x10000, 7, lib.sys_iram())
uc.mem_map_ptr(CODE_SEG << 4, 0x10000, 7, lib.sys_psram() + 20 * 0x10000)
base = CODE_SEG << 4

# the routine starts with cmp byte [fl_off], 0 (80 3E)
START = next((a for a in (0x640, 0xBF8) if bytes(uc.mem_read(base + a, 2)) == b'\x80\x3e'), None)
assert START is not None, "no V counter routine at 0640h or 0BF8h"
ads = []; end = START
for ins in Cs(CS_ARCH_X86, CS_MODE_16).disasm(bytes(uc.mem_read(base + START, 0x80)), START):
    if ins.mnemonic == 'int3':
        break
    end = ins.address + ins.size
    m = re.search(r'ptr \[0x([0-9a-f]+)\]', ins.op_str)
    if m:
        ads.append(int(m.group(1), 16))
# fl_off, frame_given + 2, left_base, cycles, frame_given [, line_pos, started] [, vcnt_max]
assert len(ads) in (5, 6, 7, 8), ads
FL, FGH, LB, CYC, FG = ads[:5]
NEW = len(ads) >= 7
VMAX = ads[-1] if len(ads) in (6, 8) else None
print("the routine at %04Xh, %d bytes, %s" % (START, end - START,
      "the line from line_pos and started where it can" if NEW else "DIV at every read"))

REGS = (UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_SI, UC_X86_REG_DI, UC_X86_REG_BP)
def w16(ad, v): uc.mem_write(ad, bytes([v & 255, (v >> 8) & 255]))
def r16(ad): return int.from_bytes(uc.mem_read(ad, 2), 'little')

bad = 0
ways = {'carry set': 0, 'no DIV': 0, 'a line before the last started': 0, 'before the frame\'s start': 0,
        'above line 261': 0, '6 less': 0}
for k in range(N):
    fl = random.choice((0, 0, 0, 0, 0, 0, 0, 1, 0x80))
    fgh = random.choice((0, 0, 0, 0, 0, 0, 0, 0, 1))
    started = random.randint(0, 262)
    m = random.randint(0, 9)
    if m < 5:     # inside the line last started, or by its ends
        pos = max(0, started * 228 - random.choice((0, 1, 2, 100, 227, 228, 229, 230, random.randint(1, 228),
                                                    random.randint(-300, 700))))
    elif m < 8:   # anywhere in the frame, and a little after it
        pos = random.randint(0, 59736 + 600)
    else:
        pos = random.randint(0, 65535)
    left = random.choice((0, -1, 1, -random.randint(0, 300), random.randint(0, 6000),
                          random.randint(-32768, 32767))) & 0xFFFF
    fg = (pos + left) & 0xFFFF if random.randint(0, 5) else random.randint(0, 65535)
    lb = random.choice((0, 0, random.randint(0, 65535)))
    cyc = (left - lb) & 0xFFFF
    vmax = random.choice((0xDA, 0xEA)) if VMAX else 0xDA

    # what the routine must give
    sl = left - 0x10000 if left & 0x8000 else left
    p = (fg - left) & 0xFFFF if sl <= 0 else fg - left if left <= fg else 0
    line = min(p // 228, 261)
    v = line if line <= vmax else line - 6

    mem = {FGH: fgh, CYC: cyc, LB: lb, FG: fg}
    if NEW:
        mem[ads[5]] = started * 228; mem[ads[6]] = started
    if VMAX:
        mem[VMAX] = vmax
    uc.mem_write(FL, bytes([fl]))
    for ad, val in mem.items():
        w16(ad, val)
    regs = [random.randint(0, 65535) for r in REGS]
    for r, val in zip(REGS, regs):
        uc.reg_write(r, val)
    for r, val in ((UC_X86_REG_DS, 0), (UC_X86_REG_SS, 0), (UC_X86_REG_ES, 0x5555), (UC_X86_REG_CS, CODE_SEG)):
        uc.reg_write(r, val)
    uc.reg_write(UC_X86_REG_SP, STACK); w16(STACK, RET); w16(STACK + 2, 0x5A5A)
    uc.reg_write(UC_X86_REG_EFLAGS, 2 | random.choice((0, 1)))
    uc.emu_start(base + START, base + RET, count=200)

    want = list(regs)
    if fl or fgh:
        wcf = 1; ways['carry set'] += 1
    else:
        wcf = 0; want[0] = (regs[0] & 0xFF00) | (v & 255)
        d = started * 228 - p
        if NEW and 0 < d <= 228: ways['no DIV'] += 1
        if NEW and d > 228: ways['a line before the last started'] += 1
        if sl > 0 and left > fg: ways['before the frame\'s start'] += 1
        if p // 228 > 261: ways['above line 261'] += 1
        if line > vmax: ways['6 less'] += 1
    out = [uc.reg_read(r) for r in REGS]
    cf = uc.reg_read(UC_X86_REG_EFLAGS) & 1
    ok = (out == want and cf == wcf and uc.reg_read(UC_X86_REG_IP) == RET
          and uc.reg_read(UC_X86_REG_SP) == STACK + 2 and r16(STACK + 2) == 0x5A5A
          and uc.mem_read(FL, 1)[0] == fl and all(r16(ad) == val for ad, val in mem.items()))
    if not ok:
        bad += 1
        if bad <= 6:
            print("state %d: lines off %02X, frame_given %d:%04X, cycles %04X, left_base %04X, started %d: "
                  "position %d, line %d; AX %04X -> %04X (must be %04X), carry %d (must be %d), the others %s"
                  % (k, fl, fgh, fg, cyc, lb, started, p, line, regs[0], out[0], want[0], cf, wcf,
                     "kept" if out[1:] == want[1:] else "CHANGED"))
print("%d states, %d wrong (%s)" % (N, bad, ', '.join("%s %d" % kv for kv in ways.items())))
sys.exit(1 if bad else 0)
