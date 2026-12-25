#!/usr/bin/env python3
"""The line routine of translated code (LINE, ws/drc_rt.c put_line: the
start of a line interrupt's line and the interrupt, without going back to
C) of two host libraries, each run on its own in Unicorn from the same
random states: the way out (the common exit's RETF, DYN, the block of
0038h), AX, BX, CX, DX, BP, SP and the whole internal RAM must be the same
after it (but the bytes below the x86 stack pointer: what the routines
pushed and popped).

usage: linediff.py old/libdrcsys.so new/libdrcsys.so rom.gg [states [seed]]
       (libdrcsys_sms.so and a .sms for smsswan)

The first library's routine starts at 0780h, as before the routine was
rewritten; the second's where it says: after its common exit when that
comes first. The variables' places are read from the second routine's
instructions, in the order it first names them (the list below: a routine
that names others, or in another order, is not one this test knows).
SI and DI are not compared: translated code's scratch registers, left as
each routine used them.
"""
import sys, ctypes, random, re, shutil, tempfile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_CODE
from unicorn.x86_const import *
from capstone import Cs, CS_ARCH_X86, CS_MODE_16

OLD, NEW, ROM = sys.argv[1], sys.argv[2], sys.argv[3]
N = int(sys.argv[4]) if len(sys.argv) > 4 else 20000
random.seed(int(sys.argv[5]) if len(sys.argv) > 5 else 1)
CODE_SEG, SENT, STACK = 0x4000, 0xD000, 0xEFFC   # (as drcsys.py: the code banks, the far return, free internal RAM)
LINE, LINE_END = 0x780, 0x920                    # (drc_rt.c: STUB_LINE, STUB_CTL)
base = CODE_SEG << 4
md = Cs(CS_ARCH_X86, CS_MODE_16)

class Machine:
    def __init__(self, path):
        # (a copy: the two may be the same file, and each needs its own variables)
        t = tempfile.mkdtemp() + '/lib.so'; shutil.copy(path, t)
        self.lib = ctypes.CDLL(t)
        self.lib.sys_iram.restype = ctypes.c_void_p
        self.lib.sys_psram.restype = ctypes.c_void_p
        assert self.lib.sys_init(ROM.encode(), 1, 0)
        self.iram = self.lib.sys_iram()
        self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        self.uc.mem_map_ptr(0, 0x10000, 7, self.iram)
        self.uc.mem_map_ptr(base, 0x10000, 7, self.lib.sys_psram() + 20 * 0x10000)
        self.uc.mem_map(SENT << 4, 0x1000)
        self.ins = []
        for ins in md.disasm(bytes(self.uc.mem_read(base + LINE, LINE_END - LINE)), LINE):
            if ins.mnemonic == 'int3':
                break
            self.ins.append(ins)
        # DYN: where the near JMP that leaves the routine goes
        self.dyn = next(int(i.op_str, 16) for i in self.ins if i.mnemonic == 'jmp'
                        and re.fullmatch(r'0x[0-9a-f]+', i.op_str) and not LINE <= int(i.op_str, 16) < LINE_END)
        # the entry: after the common exit (mov [z80.a], ax ... retf) when the routine starts with it
        self.entry = LINE
        if self.ins[0].mnemonic == 'mov' and self.ins[0].op_str.endswith('], ax'):
            self.entry = next(i for i in self.ins if i.mnemonic == 'retf').address + 1
        self.out = None
        self.uc.hook_add(UC_HOOK_CODE, self.left, None, SENT << 4, (SENT << 4) + 0x40)
        self.uc.hook_add(UC_HOOK_CODE, self.left, None, base + self.dyn, base + self.dyn)

    def left(self, uc, addr, size, ud):
        self.out = ('DYN' if addr == base + self.dyn else 'RETF' if addr == SENT << 4
                    else '0038h' if addr == (SENT << 4) + 0x20 else 'at %X' % addr)
        uc.emu_stop()

    def places(self):
        ads = []
        for i in self.ins:
            m = re.search(r'\[0x([0-9a-f]+)\]', i.op_str)
            if m and int(m.group(1), 16) not in ads:
                ads.append(int(m.group(1), 16))
        return ads

old = Machine(OLD); new = Machine(NEW)
names = ['z80.a', 'z80.c', 'z80.e', 'z80.l', 'z80.sp', 'cur_seg', 'cycles', 'fl_off', 'ram_fail', 'left_base', 'reg0',
         'frame_given_hi', 'halted', 'started', 'line_counter', 'line_pos', 'frame_given', 'reg10', 'present_m1', 'iff1',
         'vcounter', 'line_pending', 'irq', 'irq_debt', 'link', 'im', 'r', 'pc', 'fast38_seg', 'keys1', 'fast38_bank',
         'fast38']
ads = new.places()
SMS = len(ads) == len(names)   # (smsswan alone compares with a variable, the view's last line)
if not SMS:
    names.remove('present_m1')
assert len(ads) == len(names), "the second routine names %d places, not %d" % (len(ads), len(names))
V = dict(zip(names, ads))
assert V['frame_given_hi'] == V['frame_given'] + 2 and V['fast38_seg'] == V['fast38'] + 2 and V['z80.c'] == V['z80.a'] + 2
print("the first: %d instructions, entry %04Xh; the second: %d instructions, entry %04Xh; %s"
      % (len(old.ins), old.entry, len(new.ins), new.entry, "smsswan" if SMS else "ggswan"))
assert old.dyn == new.dyn

# the same internal RAM in both to start with
ctypes.memmove(new.iram, old.iram, 0x10000)
def put(name, val, n):
    b = int(val & (0xFFFF if n == 2 else 0xFF)).to_bytes(n, 'little')
    old.uc.mem_write(V[name], b); new.uc.mem_write(V[name], b)
R = random.randint; C = random.choice
REGS = (UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_BP, UC_X86_REG_SP)
SCRATCH = (UC_X86_REG_SI, UC_X86_REG_DI)
where = dict((a, n) for n, a in V.items())
bad = 0; ways = {}
for k in range(N):
    # most states pass most checks: each check is failed in a few
    left = C((R(-227, 0), R(-227, 0), R(-227, 0), 0, -227, -228, 1, R(-400, 300), R(-32768, 32767)))
    lb = C((0, R(0, 3000), R(0, 3000), R(0, 65535)))
    put('cycles', left - lb, 2); put('left_base', lb, 2)
    put('fl_off', C((0,) * 12 + (1,)), 1); put('ram_fail', C((0,) * 14 + (1,)), 1)
    put('reg0', R(0, 255) | (0x10 if R(0, 11) else 0), 1)
    put('halted', C((0,) * 9 + (1, 0x100, 0x101)), 2)             # (halted, ei_pending)
    started = C((R(1, 160), R(1, 160), R(1, 160), R(1, 60), R(0, 262), 0))
    lc = C((R(0, 10), R(0, 10), R(0, 40), R(0, 255)))
    put('started', started, 2); put('line_counter', lc, 1)
    lp = started * 228 if R(0, 11) else R(0, 65535)
    put('line_pos', lp, 2)
    put('frame_given', lp + lc * 228 if R(0, 9) else R(0, 65535), 2)
    put('frame_given_hi', C((0,) * 14 + (1,)), 2)
    put('reg10', C((R(0, 20), R(0, 20), R(0, 127), 127, 128, R(0, 255))), 1)
    if SMS:
        put('present_m1', C((191, 223)), 2)
    put('iff1', C((0, 1, 1)) | C((0, 0x100)), 2)                  # (iff1, iff2)
    put('im', C((1, 1, 1, 1, 0, 2)), 1)
    put('r', R(0, 255), 1); put('pc', R(0, 65535), 2)
    for name in ('vcounter', 'irq_debt', 'link'):
        put(name, R(0, 65535), 2)
    put('line_pending', R(0, 1), 1); put('irq', R(0, 1), 1)
    put('fast38_seg', C((0, SENT, SENT)), 2); put('fast38', 0x20, 2)
    bank = R(0, 3); put('fast38_bank', bank, 1); put('keys1', bank if R(0, 5) else bank ^ 1, 1)
    sp = C((0xC000, 0xC001, 0xC002, 0xC003, 0xDFFE, 0xDFFF, 0xE000, 0xE001, 0xE002, 0xFFFF, 0, 1, R(0, 65535))
           + (R(0xC002, 0xE000),) * 12)
    regs = [R(0, 65535), R(0, 65535), R(0, 65535), R(0, 65535), sp, STACK]
    scratch = [R(0, 65535), R(0, 65535)]
    res = []
    for m in (old, new):
        uc = m.uc
        for r, val in zip(REGS + SCRATCH, regs + scratch):
            uc.reg_write(r, val)
        for r, val in ((UC_X86_REG_DS, 0), (UC_X86_REG_SS, 0), (UC_X86_REG_ES, 0x5555), (UC_X86_REG_CS, CODE_SEG)):
            uc.reg_write(r, val)
        uc.mem_write(STACK, bytes([0, 0, SENT & 255, SENT >> 8]))
        uc.reg_write(UC_X86_REG_EFLAGS, 2)
        m.out = None
        try:
            uc.emu_start(base + m.entry, 0xFFFFF, count=400)
        except Exception as e:
            m.out = 'stopped at %04X: %s' % (uc.reg_read(UC_X86_REG_IP), e)
        res.append((m.out, [uc.reg_read(r) for r in REGS]))
    ways[res[0][0]] = ways.get(res[0][0], 0) + 1
    ia = ctypes.string_at(old.iram, 0x10000); ib = ctypes.string_at(new.iram, 0x10000)
    ia = ia[:STACK - 0x20] + ia[STACK:]; ib = ib[:STACK - 0x20] + ib[STACK:]
    if res[0] != res[1] or ia != ib:
        bad += 1
        if bad <= 5:
            d = [j for j in range(len(ia)) if ia[j] != ib[j]]
            ram = ' '.join('%04X (%s) %02X/%02X' % (j, where.get(j, where.get(j - 1, '?')), ia[j], ib[j]) for j in d[:8])
            print("state %d: the first %s %s, the second %s %s; internal RAM: %s"
                  % (k, res[0][0], ' '.join('%04X' % v for v in res[0][1]),
                     res[1][0], ' '.join('%04X' % v for v in res[1][1]), ram or "the same"))
        ctypes.memmove(new.iram, old.iram, 0x10000)
print("%d states, %d not the same (the first's ways out: %s)"
      % (N, bad, ', '.join('%s %d' % kv for kv in sorted(ways.items(), key=lambda kv: str(kv[0])))))
sys.exit(1 if bad else 0)
