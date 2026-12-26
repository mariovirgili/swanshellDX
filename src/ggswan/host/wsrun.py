#!/usr/bin/env python3
"""Runs the WS build of the plugin (build/ggswan.elf) in Unicorn, from main(),
with a Game Gear ROM: the SD card calls (f_mount, f_open, f_read, f_close)
answered here, the ports and the cartridge windows emulated simply (no
interrupts: a HLT counts as a vertical blank). Prints, every N frames, the
estimated V30MZ cycles by profiler phase (prof_phase: AL CD DI PO ST IN TR
VI ID) and the Z80 addresses translated.
usage: wsrun.py build/ggswan.elf rom.gg frames [every] [keys "frame:hex,..."]
Cycles: a rough estimate, for comparing."""
import sys, os, bisect, collections
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *
import capstone

ELF, ROM, FRAMES = sys.argv[1], sys.argv[2], int(sys.argv[3])
EVERY = int(sys.argv[4]) if len(sys.argv) > 4 else 60
KEYS = dict((int(k.split(':')[0]), int(k.split(':')[1], 16)) for k in sys.argv[5].split(',')) if len(sys.argv) > 5 and sys.argv[5] else {}
f = ELFFile(open(ELF, 'rb'))
import ctypes
uc = Uc(UC_ARCH_X86, UC_MODE_16)
# memory: internal RAM, the three cartridge windows (RAM C1, ROM0 C2, ROM1
# C3: PSRAM or SRAM banks) and the linear area 40000h-FFFFFh (PSRAM banks
# (C0 << 4) | segment: C0 = 1 here, so the code cache banks are 20-25 and
# the plugin itself 30-31), all sharing the same bank buffers
psram = [ctypes.create_string_buffer(0x10000) for _ in range(32)]
sram = [ctypes.create_string_buffer(0x10000) for _ in range(8)]
iram = ctypes.create_string_buffer(0x10000)
uc.mem_map_ptr(0, 0x10000, 7, ctypes.addressof(iram))
uc.mem_map_ptr(0x100000, 0x10000, 7, ctypes.addressof(iram))   # (the 20-bit wrap: FC00:C000 is 0:8000)
LIN = 1
for seg in range(4, 16):
    uc.mem_map_ptr(seg << 16, 0x10000, 7, ctypes.addressof(psram[(LIN << 4 | seg) & 31]))
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        uc.mem_write(s['sh_addr'] & 0xFFFFF, s.data())
syms, funcs = {}, []
# (a function the linker dropped keeps its name, in an empty section at
# FFFF0000h: no symbol here - a hook by name on one would be at linear
# F0000h, inside whatever lies across the segments' boundary. gbrun.py,
# patch 540)
_sec_empty = [s['sh_size'] == 0 for s in f.iter_sections()]
for y in f.get_section_by_name('.symtab').iter_symbols():
    if isinstance(y['st_shndx'], int) and y['st_size'] and y['st_shndx'] < len(_sec_empty) and _sec_empty[y['st_shndx']]: continue
    a = y['st_value'] & 0xFFFFF
    syms.setdefault(y.name, a)
    if y['st_info']['type'] == 'STT_FUNC' and y['st_size']:
        funcs.append((a, a + y['st_size'], y.name))
funcs.sort(); starts = [x[0] for x in funcs]
def fname(a):
    i = bisect.bisect_right(starts, a) - 1
    return funcs[i][2] if i >= 0 and funcs[i][0] <= a < funcs[i][1] else '?%05X' % a

rom = open(ROM, 'rb').read()
for i in range(0, len(rom), 0x10000):
    d = rom[i:i + 0x10000]; ctypes.memmove(psram[i >> 16], d, len(d))
# (WSRUN_PATH=name: the path the menu leaves for the plugin, GAME.GG if
# not given: zxswan takes a .SNA or a .Z80 by its name)
path = os.environ.get('WSRUN_PATH', 'GAME.GG').encode() + b'\0'
for b in sram: ctypes.memmove(ctypes.addressof(b) + 0xE0, path, len(path))
ports = bytearray(256)
ports[0xC0] = LIN
win = {}
def set_win(base, buf):
    if win.get(base) is buf: return
    if base in win: uc.mem_unmap(base, 0x10000)
    uc.mem_map_ptr(base, 0x10000, 7, ctypes.addressof(buf)); win[base] = buf
bank = {'ram': 0, 'rom0': 0, 'rom1': 0}
remap_pend = [0]
def remap():
    set_win(0x10000, psram[bank['ram'] & 31] if ports[0xCE] & 1 else sram[bank['ram'] & 7])
    set_win(0x20000, psram[bank['rom0'] & 31])
    set_win(0x30000, psram[bank['rom1'] & 31])
    uc.ctl_flush_tb()   # (code written through the RAM window: the linear area sees it)
remap()

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
cost_cache = {}
# The cycles of an instruction as Mednafen's V30MZ core counts them (v30mz.c:
# what nileswan-medem runs; CLKM(memory, register) by the ModRM byte, a
# conditional jump 1 not taken and 3 taken, a segment prefix 1). WSRUN_ROUGH=1:
# the older rough estimate below (1 + 1 per memory operand, jumps 3), about
# a third higher on the translated code.
ROUGH = bool(os.environ.get('WSRUN_ROUGH'))
STR_CYC = {0xA4: 5, 0xA5: 5, 0xA6: 9, 0xA7: 9, 0xAA: 3, 0xAB: 3, 0xAC: 3, 0xAD: 3, 0xAE: 4, 0xAF: 4,
           0x6C: 6, 0x6D: 6, 0x6E: 7, 0x6F: 7}
def cost_m(code, cx, first):
    """(cycles, extra if the jump is taken)"""
    i = 0; c = 0; rep = False
    while i < len(code) and code[i] in (0x26, 0x2E, 0x36, 0x3E, 0xF2, 0xF3):
        if code[i] in (0xF2, 0xF3): rep = True
        else: c += 2 if rep else 1
        i += 1
    if i >= len(code): return c + 1, 0
    op = code[i]
    m = code[i + 1] if i + 1 < len(code) else 0xC0
    mem = m < 0xC0
    def clkm(a, b): return a if mem else b
    if rep and op in STR_CYC:
        # (the hook runs once for each turn and once more with CX = 0)
        return c + (5 if first else 0) + (STR_CYC[op] if cx else 0), 0
    if op in STR_CYC: return c + (6 if op in (0xA6, 0xA7) else STR_CYC[op]), 0
    if op < 0x40:
        k = op & 7
        if k < 4:
            if (op & 0x38) == 0x38: return c + clkm(2, 1), 0          # CMP
            return c + (clkm(3, 1) if k < 2 else clkm(2, 1)), 0
        if k < 6: return c + 1, 0
        if op in (0x27, 0x2F): return c + 10, 0
        if op in (0x37, 0x3F): return c + 9, 0
        return c + (2 if k == 6 else 3), 0                           # push / pop of a segment
    if op < 0x60: return c + 1, 0
    if op == 0x60: return c + 9, 0
    if op == 0x61: return c + 8, 0
    if op in (0x68, 0x6A): return c + 1, 0
    if op in (0x69, 0x6B): return c + clkm(4, 3), 0
    if 0x70 <= op < 0x80: return c + 1, 2
    if op < 0x84: return c + clkm(3, 1), 0
    if op < 0x86: return c + clkm(2, 1), 0
    if op < 0x88: return c + clkm(5, 3), 0
    if op < 0x8E: return c + 1, 0
    if op == 0x8E: return c + clkm(3, 2), 0
    if op == 0x8F: return c + clkm(3, 1), 0
    if op < 0x98: return c + 3, 0
    if op < 0x9A: return c + 1, 0
    if op == 0x9A: return c + 10, 0
    if op == 0x9C: return c + 2, 0
    if op == 0x9D: return c + 3, 0
    if op == 0x9E: return c + 4, 0
    if op == 0x9F: return c + 2, 0
    if op < 0xC0: return c + 1, 0                                    # A0-A3, A8, A9, B0-BF
    if op < 0xC2: return c + clkm(5, 3), 0
    if op < 0xC4: return c + 6, 0
    if op < 0xC6: return c + 6, 0
    if op < 0xC8: return c + 1, 0
    if op == 0xC8: return c + 19, 0
    if op == 0xC9: return c + 2, 0
    if op == 0xCA: return c + 9, 0
    if op == 0xCB: return c + 8, 0
    if op in (0xCC, 0xCD): return c + 10, 0
    if op == 0xCF: return c + 10, 0
    if op in (0xD0, 0xD1): return c + clkm(3, 1), 0
    if op in (0xD2, 0xD3): return c + clkm(5, 3), 0
    if op == 0xD4: return c + 17, 0
    if op == 0xD5: return c + 6, 0
    if op == 0xD6: return c + 3, 0
    if op == 0xD7: return c + 5, 0
    if op < 0xE0: return c + 1, 0
    if op < 0xE2: return c + 3, 3
    if op == 0xE2: return c + 2, 3
    if op == 0xE3: return c + 1, 3
    if op < 0xE8: return c + 6, 0
    if op == 0xE8: return c + 5, 0
    if op == 0xE9: return c + 4, 0
    if op == 0xEA: return c + 7, 0
    if op == 0xEB: return c + 4, 0
    if op < 0xF0: return c + 6, 0
    if op in (0xF6, 0xF7):
        r = (m >> 3) & 7; w = op & 1
        if r < 2: return c + clkm(2, 1), 0
        if r < 4: return c + clkm(3, 1), 0
        if r < 6: return c + clkm(4, 3), 0
        if r == 6: return c + (clkm(24, 23) if w else clkm(16, 15)), 0
        return c + (clkm(25, 24) if w else clkm(18, 17)), 0
    if op == 0xFE: return c + clkm(3, 1), 0
    if op == 0xFF:
        r = (m >> 3) & 7
        return c + (clkm(3, 1), clkm(3, 1), clkm(6, 5), 12, clkm(5, 4), 10, clkm(2, 1), 1)[r], 0
    if op == 0xF4: return c + 1, 0
    return c + 4, 0                                                  # F5, F8-FD

# The cycles on the console (a SwanCrystal, measured 2026-11-16 with gbswan's
# GB_HWTEST bench, the same from internal RAM and from the cartridge's): an
# instruction takes what it takes to run or to be fetched (two bytes a cycle),
# whichever is longer, and one cycle more for each access to memory (two for a
# word at an odd address); a jump taken three more than its fetch, and one
# more to an odd address; a port 8 (10 one of the cartridge's if it waits,
# port 60h bit 3, which the menu sets unless "Fast SRAM"). Measured: nop 1,
# mov al,[bx] 2, mov ax,[bx+1] 3.5, es: mov al,[bx] 2.5, push + pop 3,
# shl ax,4 3, jmp short 4/5, jmp near 5/6, call + ret 15-16, out 8/10.
# Not modelled: the cycle more of an access through the RAM window when the
# cartridge waits (port 60h bit 1), and a word at an odd address is seen only
# where the address is in the instruction.
JUMPS = (0xE8, 0xE9, 0xEA, 0xEB, 0xC2, 0xC3, 0xCA, 0xCB, 0xCF, 0x9A)
STACK = {0x06: 1, 0x0E: 1, 0x16: 1, 0x1E: 1, 0x07: 1, 0x17: 1, 0x1F: 1, 0x68: 1, 0x6A: 1, 0x9C: 1, 0x9D: 1,
         0xE8: 1, 0xC2: 1, 0xC3: 1, 0x9A: 2, 0xCA: 2, 0xCB: 2, 0xCD: 3, 0xCF: 3, 0xC9: 1, 0xD7: 1}
_mdd = []
HWP = {}      # an instruction's cycles more than it takes to run, for its length, and its accesses to memory
def accesses(code, op, m):
    """the accesses to memory of an instruction (not a string one)"""
    if not _mdd:
        import capstone as _cs
        d = _cs.Cs(_cs.CS_ARCH_X86, _cs.CS_MODE_16); d.detail = True; _mdd.append(d)
    n = STACK.get(op, 0)
    if op == 0xFF: n += (0, 0, 1, 2, 0, 0, 1, 0)[m >> 3 & 7]
    if op == 0x8D: return n
    try: ins = next(_mdd[0].disasm(code, 0))
    except StopIteration: return n
    for o in ins.operands:
        if o.type == 3:     # (memory)
            k = (1 if o.access & 1 else 0) + (1 if o.access & 2 else 0) or 1
            if o.size == 2 and o.mem.base == 0 and o.mem.index == 0 and o.mem.disp & 1: k *= 2
            n += k
    return n
def cost_hw(code, cx, first):
    """(cycles, extra if the jump is taken, 1: a jump)"""
    n = len(code); i = 0
    while i < n and code[i] in (0x26, 0x2E, 0x36, 0x3E, 0xF2, 0xF3): i += 1
    if i >= n: return n / 2, 0, 0
    op = code[i]; m = code[i + 1] if i + 1 < n else 0xC0
    if op in STR_CYC:
        c, ex = cost_m(code, cx, first)
        return c, 0, 0
    if 0x50 <= op < 0x60: return 1.5, 0, 0
    if op == 0x90: return 1, 0, 0
    if 0x70 <= op < 0x80 or 0xE0 <= op < 0xE4: return max(1, n / 2), 3, 1
    if op == 0xEB: return 4, 0, 1
    if op == 0xE9: return 5, 0, 1
    if op == 0xE8: return 8, 0, 1
    if op in (0xC2, 0xC3): return 7, 0, 1
    if 0xE4 <= op < 0xE8: return (8 + 2 * HWWAIT if m >= 0xC0 else 8), 0, 0
    if 0xEC <= op < 0xF0: return 8, 0, 0
    # (what the instruction takes between registers, and its accesses)
    r = bytearray(code[i:i + 2])
    if len(r) > 1: r[1] |= 0xC0
    c, ex = cost_m(bytes(r), cx, first)
    HWP[code] = (max(0, n / 2 - c), accesses(code, op, m))
    return max(c, n / 2) + accesses(code, op, m), 0, 1 if op in JUMPS or (op == 0xFF and (m >> 3 & 7) in (2, 3, 4, 5)) else 0
HWWAIT = 0 if os.environ.get('WSRUN_FAST') or os.environ.get('GBRUN_FAST') else 1     # WSRUN_FAST=1, GBRUN_FAST=1: the cartridge does not wait

def cost(code):
    c = cost_cache.get(code)
    if c is not None: return c
    try: i = next(md.disasm(code, 0)); m, ops = i.mnemonic, i.op_str
    except StopIteration: m, ops = '?', ''
    c = 1 + ops.count('[')
    if m == 'lcall' or (m == 'call' and ':' in ops): c = 10
    elif m == 'call': c = 5
    elif m in ('retf', 'lret', 'iret'): c = 8
    elif m == 'ret': c = 5
    elif m.startswith('j') or m.startswith('loop'): c = 3
    elif m in ('push', 'pop'): c = 2 + ops.count('[')
    elif m in ('div', 'idiv'): c = 16
    elif m in ('mul', 'imul'): c = 3
    elif m in ('in', 'out'): c = 6
    cost_cache[code] = c
    return c

st = {'cyc': 0, 'frame': 0}
# WSRUN_RT=1: the WS interrupts in real time (vertical blank at line 144,
# the line match at port 03h's line), through the vector table, at the
# cycle they come (as estimated): a HLT waits for the next one. Without
# it a HLT counts as a vertical blank and the end of the screen at once.
# WSRUN_RTLOG=1: each interrupt and each change of frame_waiting, by line
RT = os.environ.get('WSRUN_RT'); RTLOG = os.environ.get('WSRUN_RTLOG')
rt = {'line': 0, 'abs': 0, 'pend': 0}
def rt_total():
    return ports[0x16] + 1 if ports[0x16] else 159
hbl = {'cnt': 0}
def rt_lines_to(abs_line):
    # every line from the last one seen to abs_line: the events latched
    t = rt_total()
    while rt['abs'] < abs_line:
        rt['abs'] += 1
        l = rt['abs'] % t
        if l == ports[0x03]: ports[0xB4] |= 0x10
        if l == 144: ports[0xB4] |= 0x40; rt['stuck'] = 0
        # the HBlank timer (ports A2h, A4h, A8h), a count a line, as the
        # line starts (ares and Mednafen have it there, with the line
        # match): at 1 it asks for its interrupt - enabled or not, the
        # wiki's note - and with bit 1 starts again from the reload value
        if hbl['cnt'] == 1: ports[0xB4] |= 0x80
        if ports[0xA2] & 1 and hbl['cnt']:
            hbl['cnt'] -= 1
            if not hbl['cnt'] and ports[0xA2] & 2: hbl['cnt'] = ports[0xA4] | ports[0xA5] << 8
# WSRUN_RTLOSE=1: a line match pending when the VBlank is served is not
# served until the next VBlank (as the console seemed to do, patch 369)
RTLOSE = os.environ.get('WSRUN_RTLOSE')
def rt_due():
    m = ports[0xB4] & ports[0xB2] & 0xD0
    if rt.get('stuck'): m &= ~0x10
    return m
CLIX = os.environ.get('WSRUN_CLI')
cli_st = [0, '']; cli_n = collections.Counter(); cli_sum = collections.Counter(); cli_max = collections.Counter()
OPSPREV = {}
PH = 'AL CD DI PO ST IN TR VI ID'.split()
ph_c = collections.Counter(); fn_c = collections.Counter(); tr_pcs = collections.Counter()
# WSRUN_VI=1: the VI phase (video_present) by function, in each report
VIX = os.environ.get('WSRUN_VI'); vi_c = collections.Counter()
PROF = syms['prof_phase']
# the code cache's first linear segment (msxswan: 6000h; its cartridge is at 4000h)
CODE_BASE = 0x60000 if 'msx_lin_bank' in syms else 0x40000
# (the code cache's end: msxswan's five banks since patch 337, the others' six)
CODE_END = 0xB0000 if 'msx_lin_bank' in syms else 0xA0000
PCSYM = syms['z80'] + 22   # z80.pc
# WSRUN_WSKEYS="frame:hex,frame:hex": the WonderSwan's own keys from that
# frame on, as ws_keypad_scan gives them (002 START, 004 A, 008 B, 010-080
# X1-X4, 100-800 Y1-Y4): what main.c's read_keys does with them (sfswan's
# keyboard on the screen)
WS_KEYS = dict((int(x.split(':')[0]), int(x.split(':')[1], 16)) for x in os.environ.get('WSRUN_WSKEYS', '').split(',') if x)
# WSRUN_STARTKEYS="reads:hex,reads:hex": the keys while the plugin starts
# (frame 0, where no frame goes by to change them), from that many reads of
# the keypad's port on - three a scan: "0:040,60:004" is X3 held, then A
# (ggswan's long bench and the A it waits for after it)
START_KEYS = sorted((int(x.split(':')[0]), int(x.split(':')[1], 16)) for x in os.environ.get('WSRUN_STARTKEYS', '').split(',') if x)
kp_reads = [0]
fail_in = [0]
ws_keys = [WS_KEYS.get(0, 0)]   # (frame 0: held while the plugin starts)
def h_in(uc, port, size, ud):
    if port == 0x02: return int(st['cyc'] // 256) % (ports[0x16] + 1 if ports[0x16] else 159)   # (LCD_VTOTAL: refresh.h)
    if port == 0xB5:
        # the keypad, a group at a time (ws_keypad_scan): WSRUN_WSKEYS
        k, g = ws_keys[0], ports[0xB5]
        if START_KEYS and st['frame'] == 0:
            for n0, v0 in START_KEYS:
                if kp_reads[0] >= n0: k = v0
            kp_reads[0] += 1
        if fail_in[0]:
            # (WSRUN_FAILGO: no key for 30 reads, then A)
            fail_in[0] += 1; k = 0x004 if fail_in[0] > 90 else 0
        return (g & 0xF0) | ((k >> 8) & 15 if g & 0x10 else 0) | ((k >> 4) & 15 if g & 0x20 else 0) | (k & 15 if g & 0x40 else 0)
    if port == 0xA8:
        # (the HBlank timer's counter, a line of 256 cycles each: what
        # drc_rt.c's bench counts its lines with. Stopped, it keeps its
        # value - the bench reads it after stopping it, the compiler's
        # order)
        if RT:
            rt_lines_to(int(st['cyc'] // 256)); v = hbl['cnt']
        else:
            v = max(0, hbl_t[1] - (int(st['cyc'] // 256) - hbl_t[0])) if ports[0xA2] & 1 else hbl_t[2]
        return v & 0xFF if size == 1 else v
    if port == 0xE4: return 0xFFFF
    if port == 0xA0: return 0x86   # (Color)   # (nileswan: segment mask)
    return ports[port] if size == 1 else ports[port] | ports[port + 1] << 8
BANKPORT = {0xC1: 'ram', 0xC2: 'rom0', 0xC3: 'rom1', 0xD0: 'ram', 0xD2: 'rom0', 0xD4: 'rom1'}
hbl_t = [0, 0, 0]
# WSRUN_SCRCHK=1: the scroll each of the 144 lines of a WS screen is drawn
# with (the writes to ports 10h and 11h, in effect from the line after the
# one they are made on) against the list of splits the plugin holds for that
# screen (act_line, act_val, act_y, act_sq, act_vy, read when the end of the
# screen writes entry 0): the screens with a line that differs, and the
# lines (a split served a line late, or a list not followed). From frame
# 101 on. WSRUN_SCRCHK=2: the first three such screens, list and writes.
SCRCHK = os.environ.get('WSRUN_SCRCHK'); scr = {'ev': [], 'exp': None, 'frames': 0, 'badf': 0, 'badx': 0, 'bady': 0, 'first': None, 'shown': 0}
def scr_done():
    e = scr['exp']
    if e is None: return
    n, line, val, ys, sq, vy, x0, y0, base, sqt = e
    effx = [x0] * 144; effy = [y0] * 144
    for (al, p_, v_) in scr['ev']:
        l = al - base            # the line of that screen, 0 its first
        if l < 0 or l >= 143: continue
        tgt = effx if p_ == 0x10 else effy
        for k in range(l + 1, 144): tgt[k] = v_
    bx = by = 0; k = 0; wrong = []
    for l in range(144):
        while k + 1 < n and line[k + 1] <= l: k += 1
        ex = val[k]; ey = (vy + l // 3) & 255 if sqt else ys[k] if (sq and k) else vy
        if effx[l] != ex: bx += 1; wrong.append((l, 'X', effx[l], ex))
        if effy[l] != ey: by += 1; wrong.append((l, 'Y', effy[l], ey))
    scr['frames'] += 1; scr['badx'] += bx; scr['bady'] += by
    if bx or by:
        scr['badf'] += 1
        if scr['first'] is None: scr['first'] = (st['frame'], bx, by, n, sq)
        if SCRCHK == '2' and scr['shown'] < 3:
            scr['shown'] += 1
            print('SCRCHK frame %d: list of %d, lines %s' % (st['frame'], n, list(line[:n])))
            print('   values %s' % list(val[:n]))
            print('   writes (line, port, value): %s' % [(al - base, '%02X' % p_, v_) for (al, p_, v_) in scr['ev']][:60])
            print('   lines (line, which, drawn with, the list\'s): %s' % wrong[:12])
def scr_out(uc, p, v):
    al = int(st['cyc'] // 256); l = al % rt_total()
    if p == 0x10 and l >= 144:
        # the end of the screen: the last screen's lines, then the list for the next
        scr_done()
        n = uc.mem_read(syms['act_n'], 1)[0]
        scr['exp'] = [n, bytes(uc.mem_read(syms['act_line'], 112)), bytes(uc.mem_read(syms['act_val'], 112)),
                      bytes(uc.mem_read(syms['act_y'], 112)) if 'act_y' in syms else bytes(112),
                      uc.mem_read(syms['act_sq'], 1)[0] if 'act_sq' in syms else 0, uc.mem_read(syms['act_vy'], 1)[0], v, None, al - l + rt_total(),
                      uc.mem_read(syms['act_sqt'], 1)[0] if 'act_sqt' in syms else 0]
        scr['ev'] = []
    elif p == 0x11 and l >= 144 and scr['exp'] is not None and scr['exp'][7] is None:
        scr['exp'][7] = v
    elif scr['exp'] is not None:
        scr['ev'].append((al, p, v))
def h_out(uc, port, size, value, ud):
    for i in range(size):
        p = (port + i) & 255; v = (value >> (8 * i)) & 255
        if SCRCHK and p in (0x10, 0x11) and st['frame'] >= 101 and 'act_n' in syms: scr_out(uc, p, v)
        if p == 0xA2:
            # (the HBlank timer started, from its reload value, or stopped)
            if v & 1 and not ports[p] & 1:
                hbl_t[0] = int(st['cyc'] // 256); hbl_t[1] = ports[0xA4] | ports[0xA5] << 8
            elif ports[p] & 1 and not v & 1:
                hbl_t[2] = max(0, hbl_t[1] - (int(st['cyc'] // 256) - hbl_t[0]))
        if RT and p in (0xA2, 0xA4, 0xA5): rt_lines_to(int(st['cyc'] // 256))   # (the lines up to now with the old values)
        ports[p] = v
        if p in (0xA4, 0xA5): hbl['cnt'] = ports[0xA4] | ports[0xA5] << 8   # (the reload value: the counter takes it at once)
        if p == 0xB6: ports[0xB4] &= ~v & 255
        if p in (0xC1, 0xC2, 0xC3, 0xD0, 0xD2, 0xD4):
            bank[BANKPORT[p]] = (bank[BANKPORT[p]] & 0xFF00) | v
        elif p in (0xD1, 0xD3, 0xD5):
            k = BANKPORT[p - 1]; bank[k] = (bank[k] & 0xFF) | v << 8
        if p == 0x52 and v & 0x80 and SDMA:
            src = ports[0x4A] | ports[0x4B] << 8 | (ports[0x4C] & 15) << 16
            n = ports[0x4E] | ports[0x4F] << 8
            sdma_chunks.append((st['cyc'] // 256, bytes(uc.mem_read(src, n))))
            sdma_fr.append(st['frame'])
            sdma_n[0] += 1
    if 0xC0 <= port <= 0xD5:
        # (a window moved: not here, Unicorn may still run code of the
        # old one (an msxswan MegaROM of over 128 KiB, the 8-slot cache,
        # crashed it): the run stops after the OUT and moves it, below)
        remap_pend[0] = 1; uc.emu_stop()
SHOT = os.environ.get('WSRUN_SHOT'); shot = set()
STUCK = int(os.environ.get('WSRUN_STUCK', '0'))
SDMA = os.environ.get('WSRUN_SDMA')
sdma_n = [0]; sdma_chunks = []; sdma_fr = []
def sdma_save():
    # what the WS plays: each chunk from the line its DMA started (12 kHz:
    # a sample a line), cut by the next one; the last level held in the gaps
    if not SDMA or not sdma_chunks: return
    # (the chunks' bytes in order, whenever they started: two builds of
    # different speed play the same samples)
    import zlib
    print('   sound DMA: %d chunks, %d bytes, CRC %08X' % (len(sdma_chunks), sum(len(d) for t, d in sdma_chunks),
          zlib.crc32(b''.join(d for t, d in sdma_chunks))))
    # (WSRUN_SDMA_LOG=file: a line a chunk - the frame, its length, its CRC)
    if os.environ.get('WSRUN_SDMA_LOG'):
        open(os.environ['WSRUN_SDMA_LOG'], 'w').write(''.join('%d %d %08X\n' % (f, len(d), zlib.crc32(d)) for f, (t, d) in zip(sdma_fr, sdma_chunks)))
    t0 = sdma_chunks[0][0]; out = bytearray([0x80]) * (sdma_chunks[-1][0] - t0 + len(sdma_chunks[-1][1]))
    for i, (t, d) in enumerate(sdma_chunks):
        end = sdma_chunks[i + 1][0] - t0 if i + 1 < len(sdma_chunks) else len(out)
        seg = (d + bytes([d[-1]]) * max(0, end - (t - t0) - len(d)))[:end - (t - t0)]   # (the last level held)
        out[t - t0:t - t0 + len(seg)] = seg
    import wave
    w = wave.open(SDMA, 'wb'); w.setnchannels(1); w.setsampwidth(1); w.setframerate(12000); w.writeframes(bytes(out)); w.close()
import atexit; atexit.register(sdma_save)
uc.hook_add(UC_HOOK_INSN, h_in, None, 1, 0, UC_X86_INS_IN)
uc.hook_add(UC_HOOK_INSN, h_out, None, 1, 0, UC_X86_INS_OUT)

def retf(pop=0):
    sp = uc.reg_read(UC_X86_REG_SP)
    ip, cs = int.from_bytes(uc.mem_read(sp, 2), 'little'), int.from_bytes(uc.mem_read(sp + 2, 2), 'little')
    uc.reg_write(UC_X86_REG_SP, sp + 4 + pop)
    uc.reg_write(UC_X86_REG_CS, cs); uc.reg_write(UC_X86_REG_IP, ip)
rom_pos = [0]
sys_disk = open(os.environ['WSRUN_SYS'], 'rb').read() if os.environ.get('WSRUN_SYS') else None
cv_bios = open(os.environ['WSRUN_BIOS'], 'rb').read() if os.environ.get('WSRUN_BIOS') else None
cur = [rom]
STATE_F = os.environ.get('WSRUN_STATE')
state_file = [bytearray(open(STATE_F, 'rb').read()) if STATE_F and os.path.exists(STATE_F) else None]
# (WSRUN_DYN=file: the game's .dyn, read at the start and written back when
# the plugin writes it; wr_to: the file f_write goes to)
DYN_F = os.environ.get('WSRUN_DYN')
dyn_file = [bytearray(open(DYN_F, 'rb').read()) if DYN_F and os.path.exists(DYN_F) else None]
# (WSRUN_DYND=file: the one that comes with SwanShellDX, /NILESWAN/DYN/<plugin>/
# and the game's name, patch 554: only read)
DYND_F = os.environ.get('WSRUN_DYND')
dynd_file = open(DYND_F, 'rb').read() if DYND_F and os.path.exists(DYND_F) else None
wr_to = [state_file]
def sd(name):
    ax = uc.reg_read(UC_X86_REG_AX)
    if name == 'f_open':
        # (WSRUN_SYS=file: what sfswan finds at /NILESWAN/SF7000.SF, its
        # system disk; anything else opened is the ROM or disk given)
        path = bytes(uc.mem_read(uc.reg_read(UC_X86_REG_DX), 256)).split(b'\0')[0]
        if os.environ.get('WSRUN_STDBG'): print('f_open', path, uc.reg_read(UC_X86_REG_CX) & 255)
        if len(path) > 4 and path.upper()[-4:-1] == b'.PF':
            # (PROFILER SAVE: kept here, printed at the end)
            pf_file[0] = bytearray(); cur[0] = None; wr_to[0] = pf_file
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if path.upper().endswith(b'BENCH.TXT'):
            # (the long bench's lines, ggswan with X3 held at the start -
            # keys "0:040,1:044,2:0": kept here, printed at the end)
            bench_file[0] = bytearray(); cur[0] = None; wr_to[0] = bench_file
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if path.upper().endswith(b'.DYN') and path.upper().startswith(b'/NILESWAN/DYN/'):
            if dynd_file is None:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
            cur[0] = dynd_file; rom_pos[0] = 0
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if path.upper().endswith(b'.DYN'):
            # (FA_CREATE_ALWAYS: empty; FA_OPEN_ALWAYS: made if not there.
            # Read from its start; written at its end, where the plugin
            # writes after reading it all)
            mode = uc.reg_read(UC_X86_REG_CX) & 255
            if mode & 8 or (dyn_file[0] is None and mode & 0x10):
                dyn_file[0] = bytearray()
            elif dyn_file[0] is None:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
            cur[0] = bytes(dyn_file[0]); rom_pos[0] = 0
            if mode & 2: wr_to[0] = dyn_file
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if path.upper().endswith(b'.ST0'):
            # (a state's file: kept here, and in WSRUN_STATE=file from one run to the next)
            if uc.reg_read(UC_X86_REG_CX) & 2:
                state_file[0] = bytearray(); cur[0] = None; wr_to[0] = state_file
            elif state_file[0] is None:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
            else:
                cur[0] = bytes(state_file[0]); rom_pos[0] = 0
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if b'MSX.ROM' in path.upper() and b'CBIOS' not in path.upper():
            # (msxswan's own BIOS: none, C-BIOS)
            uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
        if b'CBIOS_' in path.upper():
            # (msxswan: C-BIOS from the card since patch 359: the files of
            # WSRUN_CBIOS=dir, cbios_main_msx1.rom and cbios_logo_msx1.rom)
            fn = os.path.join(os.environ.get('WSRUN_CBIOS', ''), path.split(b'/')[-1].decode().lower())
            if not os.environ.get('WSRUN_CBIOS') or not os.path.exists(fn):
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
            cur[0] = open(fn, 'rb').read()
            uc.mem_write(ax + 0xA, len(cur[0]).to_bytes(4, 'little')); rom_pos[0] = 0
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if b'SPEC48.ROM' in path.upper():
            # (zxswan: the Spectrum's ROM, WSRUN_ZXROM=file; else none)
            zr = os.environ.get('WSRUN_ZXROM')
            if not zr:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
            cur[0] = open(zr, 'rb').read()
            uc.mem_write(ax + 0xA, len(cur[0]).to_bytes(4, 'little')); rom_pos[0] = 0
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        if b'COLECO.ROM' in path.upper():
            if not cv_bios:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
            cur[0] = cv_bios
            uc.mem_write(ax + 0xA, len(cur[0]).to_bytes(4, 'little')); rom_pos[0] = 0
            uc.reg_write(UC_X86_REG_AX, 0); retf(); return
        cur[0] = sys_disk if (sys_disk and b'SF7000.SF' in path.upper()) else rom
        if b'SF7000.SF' in path.upper() and not sys_disk:
            uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
        uc.mem_write(ax + 0xA, len(cur[0]).to_bytes(4, 'little')); rom_pos[0] = 0
    elif name == 'f_read':
        # (fp AX, buff DX, btr and br on the stack: the callee pops them)
        buf = uc.reg_read(UC_X86_REG_DX)
        sp = uc.reg_read(UC_X86_REG_SP)
        n = int.from_bytes(uc.mem_read(sp + 4, 2), 'little')
        brp = int.from_bytes(uc.mem_read(sp + 6, 2), 'little')
        d = cur[0][rom_pos[0]:rom_pos[0] + n]; rom_pos[0] += len(d)
        uc.mem_write(buf, d); uc.mem_write(brp, len(d).to_bytes(2, 'little'))
        uc.reg_write(UC_X86_REG_AX, 0); retf(4); return
    elif name == 'f_write':
        # (fp AX, buff DX with its segment in CX, btw and bw on the stack)
        buf = (uc.reg_read(UC_X86_REG_CX) << 4) + uc.reg_read(UC_X86_REG_DX)
        sp = uc.reg_read(UC_X86_REG_SP)
        n = int.from_bytes(uc.mem_read(sp + 4, 2), 'little')
        bwp = int.from_bytes(uc.mem_read(sp + 6, 2), 'little')
        wr_to[0][0] += bytes(uc.mem_read(buf & 0xFFFFF, n))
        if wr_to[0] is dyn_file and DYN_F:
            open(DYN_F, 'wb').write(dyn_file[0])
        uc.mem_write(bwp, n.to_bytes(2, 'little'))
        uc.reg_write(UC_X86_REG_AX, 0); retf(4); return
    elif name == 'f_stat':
        uc.reg_write(UC_X86_REG_AX, 4); retf(); return   # FR_NO_FILE
    uc.reg_write(UC_X86_REG_AX, 0); retf()
pf_file = [None]
bench_file = [None]
SD = {syms[n]: n for n in ('f_mount', 'f_open', 'f_read', 'f_close', 'f_write', 'f_stat') if n in syms}
FAIL, FRAME, TRANS = syms['fail'], syms['gg_run_frame'], syms['drc_translate']
# WSRUN_FAILGO=1: fail() not stopped at: its wait for A runs (WSRUN_WSKEYS),
# the run ends at nile_soft_reset (back to the menu)
FAIL_GO = os.environ.get('WSRUN_FAILGO') == '1'
SOFT_RESET = syms.get('nile_soft_reset', -1)
# WSRUN_STEPPC=1: the Z80 PCs of the instructions interpreted (z80_step),
# printed at the end
STEP_AT = syms.get('z80_step', -1) if os.environ.get('WSRUN_STEPPC') else -1
STEP_HL = os.environ.get('WSRUN_STEPPC') == '2'   # (2: with HL - where an (HL) that is stepped points)
# WSRUN_WRADDR=1: the addresses of the WRITE helper's calls (printed at the end)
WRADDR_AT = syms.get('drc_helper_op', -1) if os.environ.get('WSRUN_WRADDR') else -1
# WSRUN_HELPERS=frame: from that WonderSwan frame on, the helper's calls by
# what they do and their argument (a port, an address), a frame's mean,
# printed at the end (patch 545)
HELP_FROM = int(os.environ['WSRUN_HELPERS']) if os.environ.get('WSRUN_HELPERS') else None
HELP_AT = syms.get('drc_helper_op', -1) if HELP_FROM is not None else -1
help_n = collections.Counter(); help_f = [0, 0]
def _help_print():
    if HELP_AT == -1 or help_f[1] <= help_f[0]: return
    n_ = ['?', 'WRITE', 'OUT', 'IN', 'STEP', 'OUTI', 'OUTD', 'MAP', 'SYNC', 'PSG', 'VWAIT']
    fr_ = help_f[1] - help_f[0]
    print('   helpers by what they do, a frame (frames %d-%d): ' % (help_f[0], help_f[1]) + ', '.join('%s %04X %.1f' % (n_[k[0]] if k[0] < len(n_) else k[0], k[1], v / fr_) for k, v in help_n.most_common(30)))
wr_addr = collections.Counter()
atexit.register(lambda: WRADDR_AT != -1 and print('   writes by address: ' + ', '.join('%04X %d' % (k, v) for k, v in wr_addr.most_common(24))))
step_pc = collections.Counter()
Z80MEM_AT = None
import atexit
if os.environ.get('WSRUN_PEEK'):
    atexit.register(lambda: [print('   peek %s = %s' % (n, bytes(uc.mem_read(syms[n], 2)).hex())) for n in os.environ['WSRUN_PEEK'].split(',') if n in syms])
atexit.register(_help_print)
atexit.register(lambda: STEP_AT != -1 and print('   steps by PC: ' + ', '.join('%04X %s %d' % (k[0], k[1], v) for k, v in step_pc.most_common(20))))
# (a state kept and brought back: the frames; WSRUN_STCMP=1: what is not
# as it was when kept, at the first frame run after it is brought back)
st_snap = [None, 0]
# WSRUN_STATE_FROM=elf: the state file was kept by another build (that
# ELF): its patch number is taken as this build's, and on loading, the
# internal RAM the state brings back is made from this build's own (at that
# moment) with, from the file: 4000h-FFFFh (the machine's memory, at fixed
# addresses) and the C variables both builds have with the same size, by
# name, but the plugin's own (the card, the files, the translator, the
# code cache, code addresses). For measuring only: not what the console does.
# The two logs of deferred VRAM writes (main.c: LOG_A, LOG_B in the internal
# RAM) stay this build's own, what they hold and where they are filled
# (log_start, pend_start, pend_top, defer_seen and, in drc_st, log_top,
# log_end, log_last): up to patch 534 log_start came from the state and
# drc_st's log_top did not, and the first time the log was written to VRAM
# after the load it could be C400h-F200h, 11,776 bytes of other things read
# as addresses and lengths (OutRun: a byte of the Z80's RAM among the rest,
# CBC3h, at a moment of the WS's own time, not the same in two builds).
STATE_FROM = os.environ.get('WSRUN_STATE_FROM'); st_own = [0]
ST_SKIP_PFX = ('fs', 'FatFs', 'Fsid', 'st_', 'fp', 'cfg_', 'drc_', 'cache_', 'code_bank', 'pending_', 'block_', 'o', 'cold',
               'env', 'hl_es', 'fkind', 'idle_', 'prof_', 'vblanks', 'frame_credit', 'frame_waiting', 'menu_', 'show_stats',
               'gg_cpu_', 'rd_', 'run_pc', 'in_block', 'force_nolink', 'remap', 'dyn_', 'bench_', 'diag_', '__nile', 'nilefs',
               'last_fps', 'card_state', 'cv_kp', 'exit_held', 'step_', 'stats_', 'cycles_main', 'check_', 'CSWTCH', 'defopt', 'r8x', 'r16x',
               'alu_', 'victim', 'bhead', 'cnt', 'bnxt', 'idx', 'cand', 'have', 'dead', 'sg_kind', 'mask16', 'bit16', 'text_',
               'font', 'l_', 'help', 'kp_code', 'wave_table', 'psg_volume_table', 'vol_table', 'pcm_',
               'log_', 'pend_', 'defer_', 'sync_reads')
ST_LOGS = ((0xC400, 0x0C00), (0xF200, 0x0C00))   # (main.c: LOG_A, LOG_B, LOG_SIZE)
def _objsyms(path):
    out = {}
    for sy in ELFFile(open(path, 'rb')).get_section_by_name('.symtab').iter_symbols():
        if sy['st_info']['type'] == 'STT_OBJECT' and sy['st_size'] > 0 and sy['st_value'] < 0x4000 and '.' not in sy.name:
            out[sy.name] = (sy['st_value'], sy['st_size'])
    return out
def st_convert(uc):
    mine = _objsyms(sys.argv[1]); theirs = _objsyms(STATE_FROM)
    magic = bytes(state_file[0][:4]) if state_file[0] else None
    pb = [i for i in range(32) if psram[i].raw[:4] == magic]
    if not pb:
        print('WSRUN_STATE_FROM: the state is not in the PSRAM'); return
    part0 = psram[pb[0]].raw
    new = bytearray(uc.mem_read(0, 0x10000))
    new[:4] = magic
    new[0x4000:] = part0[0x4000:]
    if 'log_start' in mine:
        for a0, n0 in ST_LOGS:
            new[a0:a0 + n0] = uc.mem_read(a0, n0)
    n = 0
    for name, (a, sz) in theirs.items():
        if name.startswith(ST_SKIP_PFX): continue
        t = mine.get(name)
        if not t or t[1] != sz: continue
        val = bytearray(part0[a:a + sz])
        if sz == 2:
            # (a near pointer into one of the other build's variables: to
            # the same place in this build's, map2_at into map1/map2)
            v = val[0] | val[1] << 8
            for nm2, (a2, s2) in theirs.items():
                if a2 <= v < a2 + s2 and nm2 in mine and a2 != mine[nm2][0]:
                    v2 = mine[nm2][0] + (v - a2); val = bytearray([v2 & 255, v2 >> 8]); break
        new[t[0]:t[0] + sz] = val; n += 1
    # (a state kept before patch 551: the list of the splits has no act_next,
    # made here as main.c's splits_prepare makes it)
    if 'act_next' in mine and 'act_next' not in theirs and 'act_line' in mine and 'act_n' in mine:
        n_ = new[mine['act_n'][0]]
        for k in range(1, n_ + 1):
            nx = (new[mine['act_line'][0] + k] - 1) & 255 if k < n_ else 144
            new[mine['act_next'][0] + k] = min(nx, 144)
    ctypes.memmove(psram[pb[0]], bytes(new), 0x10000)
    print('WSRUN_STATE_FROM: %d variables taken from the other build\'s state' % n)
def h_state(uc, a, sz, n):
    print('%s at frame %d' % (n, st['frame']))
    # (a state this build kept, later in the run: as it is)
    if n == 'state_save': st_own[0] = 1
    if n == 'state_load' and STATE_FROM and not st_own[0]: st_convert(uc)
    if n == 'state_save': st_snap[0] = (bytes(uc.mem_read(0, 0x10000)), bytes(psram[0].raw), bytes(psram[1].raw), bytes(sram[0].raw), bytes(ports))
    else: st_snap[1] = 1
def st_compare():
    st_snap[1] = 0
    now = (bytes(uc.mem_read(0, 0x10000)), bytes(psram[0].raw), bytes(psram[1].raw), bytes(sram[0].raw), bytes(ports))
    for nm, a, b in zip(('internal RAM', 'PSRAM bank 0', 'PSRAM bank 1', 'SRAM', 'ports'), st_snap[0], now):
        d = [i for i in range(len(a)) if a[i] != b[i]]
        runs = []
        for i in d:
            if runs and i - runs[-1][1] <= 8: runs[-1][1] = i
            else: runs.append([i, i])
        print('  %s: %d bytes differ: %s' % (nm, len(d), ' '.join('%04X-%04X' % (x, y) for x, y in runs[:40])))
# WSRUN_LEPROBE=present_line: why gg_line_event was called (the LINE
# stub's fast case refused), counted by the reason gg_fast_line would give
le_hist = {}
def h_leprobe(uc, a, sz, n):
    if st['frame'] < 100: return
    ax = uc.reg_read(UC_X86_REG_AX); dx = uc.reg_read(UC_X86_REG_DX)
    left = (dx << 16 | ax); left = left - (1 << 32) if left & 0x80000000 else left
    g = syms['gg']; rd = lambda ad, k=1: int.from_bytes(uc.mem_read(ad, k), 'little')
    started = rd(g + 30, 2); fg = rd(g + 34, 4)
    r = rd(g + 10); lc = rd(g + 24); lirq = rd(g) & 0x10; pend = rd(g + 23); e = started + lc
    pres = int(os.environ['WSRUN_LEPROBE'])
    why = ('left>0' if left > 0 else 'late' if left <= -228 else 'start' if started == 0 else 'r>=128' if r >= 128
           else 'nearend' if e + r + 1 >= pres - 1 else 'noirq' if not lirq else 'given' if fg != (e * 228) & 0xFFFF else 'ok?')
    z = syms['z80']; d = syms['drc_st']
    if why == 'ok?':
        why = ('halted' if rd(z + 29) else 'ei_pending' if rd(z + 30) else 'reason%d' % rd(d + 24) if rd(d + 24)
               else 'im2/stack' if rd(z + 26) and rd(z + 28) == 2 else 'sp=%04X' % rd(z + 20, 2))
    k = (why, r, started if why in ('given', 'left>0') else e)
    le_hist[k] = le_hist.get(k, 0) + 1
if os.environ.get('WSRUN_LEPROBE'):
    uc.hook_add(UC_HOOK_CODE, h_leprobe, 'le', syms['gg_line_event'], syms['gg_line_event'])
    import atexit
    atexit.register(lambda: print('line events (why, reg10, line):', sorted(le_hist.items(), key=lambda x: -x[1])[:25]))
# WSRUN_STUBTRACE=1: in the LINE stub, which check sent it to the
# common exit (the offset of the last instruction run before it)
# (the common exit: the routine's first bytes in ggswan and smsswan since
# the shorter LINE - it starts with mov [a], ax, A3h - and after the first
# two checks, 14 bytes on, in the others)
stub_hist = {}; stub_last = [0]; stub_common = [None]
def h_stub(uc, a, sz, n):
    off = a & 0xFFFF
    if stub_common[0] is None:
        stub_common[0] = 0x780 if uc.mem_read(CODE_BASE + 0x780, 1)[0] == 0xA3 else 0x780 + 14
    if off == stub_common[0] and stub_last[0]:
        stub_hist[stub_last[0]] = stub_hist.get(stub_last[0], 0) + 1
    stub_last[0] = off if off != stub_common[0] else 0
if os.environ.get('WSRUN_STUBTRACE'):
    for _b in range(6):
        uc.hook_add(UC_HOOK_CODE, h_stub, 'stub', CODE_BASE + _b * 0x10000 + 0x780, CODE_BASE + _b * 0x10000 + 0x8FF)
    import atexit
    def _stub_report():
        print('LINE stub: last offset before common:', sorted(stub_hist.items(), key=lambda x: -x[1])[:12])
        b = bytes(uc.mem_read(0x40780, 0x180)); print('stub bytes:', b.hex())
    atexit.register(_stub_report)
for _n in ('state_save', 'state_load'):
    if _n in syms:
        uc.hook_add(UC_HOOK_CODE, h_state, _n, syms[_n], syms[_n])
KEYSYM = syms['gg'] + 0   # (gg.keys: found below)
# gg.keys: 6Ch in gg_t; smsswan's VDP state is longer (the active lines,
# present_m1 at 6Ch there), so 74h (act_sq: smsswan only)
KEYOFF = 0x74 if 'act_sq' in syms else 0x6C

trail = collections.deque(maxlen=40)
jst = [0, 0, 0, 0]   # taken-jump extra, the address after it, the last address, a jump
# WSRUN_HW=1: the cycles as the console takes them (v30mz_timer.py: the
# fetches, the decoder and the execution a cycle at a time, fitted to
# ggswan's long bench on the console - patch 521; benchmodel.py is its
# check); WSRUN_HW=old: the estimate before it (cost_hw: a sum by
# instruction, 6% short on that bench)
HW = os.environ.get('WSRUN_HW')
if HW and HW != 'old':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import v30mz_timer
    TIMER = v30mz_timer.V30MZTimer(rom_16bit=True, rom_wait=0, sram_wait=1 if os.environ.get('WSRUN_SLOWSRAM') else 0, io_wait=0)   # (WSRUN_SLOWSRAM=1: port 60h 0Ah)
    _TREG = {'AX': UC_X86_REG_AX, 'BX': UC_X86_REG_BX, 'CX': UC_X86_REG_CX, 'DX': UC_X86_REG_DX,
             'SI': UC_X86_REG_SI, 'DI': UC_X86_REG_DI, 'BP': UC_X86_REG_BP, 'SP': UC_X86_REG_SP}
    _treg = lambda r: uc.reg_read(_TREG[r])     # (a register for the model: the words at odd addresses)
WATCH = dict((syms[n], n) for n in os.environ.get('WSRUN_WATCH', '').split(',') if n and n in syms)
long_n = collections.Counter(); long_max = collections.Counter(); rep_run = [0, 0]
LONGX = os.environ.get('WSRUN_LONGX'); long_hist = collections.Counter()   # (WSRUN_LONGX=1: those REPs by length and frame)
def blk_name(addr):
    if CODE_BASE <= addr < CODE_END:
        off = addr & 0xFFFF
        for lo, hi, nm in STUBS:
            if lo <= off < hi: return nm
        i = bisect.bisect_right(blk_starts, addr) - 1
        if i >= 0 and addr < blk_info[i][0]: return 'block %04X' % blk_info[i][1]
        return 'code %05X' % addr
    return fname(addr)
# WSRUN_LAND=file: every place a jump, a call, a return or an interrupt lands
# on, with how often, from frame WSRUN_LAND_FROM on - a jump to an odd
# address takes the console a cycle more (gbpar.py, which reads the file: F
# address, the plugin's own code; R offset, the routines at the start of
# each bank of code; B and T parity, the translated blocks' starts and the
# places inside them, summed). WSRUN_LONGJ=1: the conditional jumps made
# long (a short jump the other way over a jmp near: gbrelax.py), how often
# each is come to and how often its short jump is taken, from the same frame
LAND = collections.Counter() if os.environ.get('WSRUN_LAND') else None
LJ = {} if os.environ.get('WSRUN_LONGJ') else None
LAND_FROM = int(os.environ.get('WSRUN_LAND_FROM', '0')); land_p = [0, 0, None, None, 0]
_labs = sorted((v, k) for k, v in syms.items() if k and not k.endswith(('!', '&')) and not k.startswith(('.', '$')) and v >= 0x40000)
_lab_at = [x[0] for x in _labs]
def lab_name(a):
    # (the nearest label: a function's, or one of the assembly's)
    j = bisect.bisect_right(_lab_at, a) - 1
    return '%s+%X' % (_labs[j][1], a - _labs[j][0]) if j >= 0 and a - _labs[j][0] < 0x2000 else '%05X' % a
def land_code(uc, addr, size):
    if not land_p[4]: land_p[4] = st['frame']
    if addr != land_p[0] and addr != land_p[1]:
        # (not the instruction after the last one, nor the last one again - a REP's turns)
        if LAND is not None:
            if CODE_BASE <= addr < CODE_END:
                i = bisect.bisect_right(blk_starts, addr) - 1
                if i >= 0 and addr < blk_info[i][0]: LAND['B' if blk_starts[i] == addr else 'T', addr & 1] += 1
                else: LAND['R', addr & 0xFFFF] += 1
            else: LAND['F', addr] += 1
    if LJ is not None:
        if land_p[2] is not None:
            if addr == land_p[2] + 5: LJ[land_p[3]][1] += 1
            land_p[2] = None
        if size == 2:
            code = bytes(uc.mem_read(addr, 3))
            if 0x70 <= code[0] <= 0x7F and code[1] == 3 and code[2] == 0xE9:
                key = ('translated code' if addr >= blk_starts[0] else 'the routines') if CODE_BASE <= addr < CODE_END and blk_starts else lab_name(addr)
                LJ.setdefault(key, [0, 0])[0] += 1
                land_p[2] = addr; land_p[3] = key
    land_p[0] = addr + size; land_p[1] = addr
def land_end():
    fr = max(1, st['frame'] - max(LAND_FROM, land_p[4]) + 1)
    if LAND is not None:
        with open(os.environ['WSRUN_LAND'], 'w') as f:
            f.write('frames %d\n' % fr)
            for (k, a), v in sorted(LAND.items()): f.write('%s %X %d\n' % (k, a, v))
    if LJ is not None:
        print('conditional jumps made long, a frame (come to, the short jump taken), over %d frames:' % fr)
        for k, v in sorted(LJ.items(), key=lambda kv: -kv[1][1]):
            print('   %-40s %8.1f %8.1f' % (k, v[0] / fr, v[1] / fr))
        print('   %-40s %8.1f %8.1f' % ('all', sum(v[0] for v in LJ.values()) / fr, sum(v[1] for v in LJ.values()) / fr))
if LAND is not None or LJ is not None:
    import atexit; atexit.register(land_end)
def h_code(uc, addr, size, ud):
    n = fname(addr)
    if n[0] == '?': n = '?%03X' % (addr >> 8)
    if not trail or trail[-1][0] != n: trail.append([n, addr])
    else: trail[-1][1] = addr
    if (LAND is not None or LJ is not None) and st['frame'] >= LAND_FROM: land_code(uc, addr, size)
    if addr in SD:
        sd(SD[addr]); return
    if addr == FAIL:
        ax, dx, cx = (uc.reg_read(r) for r in (UC_X86_REG_AX, UC_X86_REG_DX, UC_X86_REG_CX))
        txt = bytes(uc.mem_read((dx << 4) + ax, 16)).split(b'\0')[0]
        if not FAIL_GO:
            raise SystemExit('fail(%r, %04X)' % (txt, cx))
        print('fail(%r, %04X): waiting for A' % (txt, cx)); fail_in[0] = 1
    if addr == SOFT_RESET:
        raise SystemExit('back to the menu (nile_soft_reset) after %d keypad reads' % (fail_in[0] - 1))
    if addr in COUNT_AT: counts[COUNT_AT[addr]] += 1
    if addr == WRADDR_AT:
        _d = bytes(uc.mem_read(syms['drc_st'] + 18, 4))
        if _d[0] == 1: wr_addr[(_d[2] | _d[3] << 8)] += 1
    if addr == HELP_AT and st['frame'] >= HELP_FROM:
        _d = bytes(uc.mem_read(syms['drc_st'] + 18, 4))
        if not help_n: help_f[0] = st['frame']
        help_f[1] = st['frame'] + 1
        help_n[(_d[0], _d[2] | _d[3] << 8)] += 1
    if addr == STEP_AT:
        _b = uc.mem_read(syms['z80'] + 22, 2); _p = _b[0] | _b[1] << 8
        _k = bytes(uc.mem_read(Z80MEM_AT(_p), 4)).hex() if Z80MEM_AT else ''
        if STEP_HL:
            _b = uc.mem_read(syms['z80'] + 6, 2); _k += ' HL=%04X' % (_b[0] | _b[1] << 8)
        step_pc[(_p, _k)] += 1
    if addr in WATCH:
        # WSRUN_WATCH=function,...: every call, with the Game Gear frame and
        # line, the bytes in the log of deferred VRAM writes and the caller
        gf = int.from_bytes(uc.mem_read(syms['gg'] + KEYOFF, 4), 'little')
        sp = (uc.reg_read(UC_X86_REG_SS) << 4) + uc.reg_read(UC_X86_REG_SP)
        ret = int.from_bytes(uc.mem_read(sp, 2), 'little') + (int.from_bytes(uc.mem_read(sp + 2, 2), 'little') << 4)
        print('   WATCH %s: frame %d (Game Gear %d), log %d bytes, Z80 pc %04X, called from %s' % (
            WATCH[addr], st['frame'], gf, int.from_bytes(uc.mem_read(syms['drc_st'] + 304, 2), 'little') - int.from_bytes(uc.mem_read(syms['log_start'], 2), 'little'),
            int.from_bytes(uc.mem_read(PCSYM, 2), 'little'), fname(ret & 0xFFFFF)))
    if addr == TRANS:
        tr_pcs[uc.reg_read(UC_X86_REG_DX)] += 1
        last_tr[0] = uc.reg_read(UC_X86_REG_DX)
    if addr == PSW and last_tr[0] is not None:
        # psram_write(which, off, src, len): the block just translated
        which = uc.reg_read(UC_X86_REG_AX) & 255; off = uc.reg_read(UC_X86_REG_DX)
        ln = int.from_bytes(uc.mem_read((uc.reg_read(UC_X86_REG_SS) << 4) + uc.reg_read(UC_X86_REG_SP) + 4, 2), 'little')
        if which < 6:
            base = CODE_BASE + which * 0x10000 + off
            i = bisect.bisect_left(blk_starts, base)
            blk_starts.insert(i, base); blk_info.insert(i, (base + ln, last_tr[0]))
        last_tr[0] = None
    if addr == FRAME and st.pop('frame_again', 0):
        pass
    elif addr == FRAME:
        st['f0'] = st['cyc']
        st['frame'] += 1
        fr = st['frame']
        if st_snap[1] and st_snap[0] and os.environ.get('WSRUN_STCMP'): st_compare()
        if fr in KEYS: pending_keys[0] = KEYS[fr]
        # WSRUN_HZ=60|75|50: the VIDEO page's REFRESH, set at the first frame
        if fr == 1 and os.environ.get('WSRUN_HZ'):
            m = {'60': 0, '75': 1, '50': 2}[os.environ['WSRUN_HZ']]
            v = (200, 158, 238)[m]
            ports[0x16] = v; ports[0x17] = v - 3
            uc.mem_write(syms['refresh_mode'], bytes([m])); uc.mem_write(syms['refresh_lines'], bytes([v + 1]))
            uc.mem_write(syms['frame_earn'], ((7547, 5992, 9007)[m]).to_bytes(2, 'little'))
        if os.environ.get('WSRUN_ZXDBG'):
            z = bytes(uc.mem_read(syms['zx'], 16))
            print('frame', fr, 'zx', z.hex(), 'z80', bytes(uc.mem_read(syms['z80'], 40)).hex())
        # WSRUN_POKE=symbol:hex[,symbol:hex]: bytes written at the start
        # of every frame (what a key of the WonderSwan would set)
        for pk in os.environ.get('WSRUN_POKE', '').split(','):
            if pk:
                uc.mem_write(syms[pk.split(':')[0]], bytes([int(pk.split(':')[1], 16)]))
        # WSRUN_POKE1=frame:symbol:hex: a byte written once, at that frame's start
        for pk in os.environ.get('WSRUN_POKE1', '').split(','):
            if pk and int(pk.split(':')[0]) == fr:
                uc.mem_write(syms[pk.split(':')[1]], bytes([int(pk.split(':')[2], 16)]))
        uc.mem_write(syms['gg'] + KEYOFF, bytes([pending_keys[0]]))   # gg.keys (read_keys: none here)
        if fr in WS_KEYS: ws_keys[0] = WS_KEYS[fr]
        if os.environ.get('WSRUN_STDBG') and 'st_held' in syms and fr % 10 == 0: print('ST', fr, ws_keys[0], [uc.mem_read(syms[n], 1)[0] for n in ('st_held', 'st_req', 'st_wait', 'st_t0', 'vblanks')])
        if SF_TYPE: sf_type(fr)
        # (WSRUN_SHOTF=1: the shots at each frame's start, not at a HLT)
        if SHOT and os.environ.get('WSRUN_SHOTF') and fr % EVERY == 0:
            open('%s_%05d.wsd' % (SHOT, fr), 'wb').write(bytes(uc.mem_read(0, 0x10000)) + bytes(ports))
        if fr % EVERY == 0: report(fr)
        if fr >= FRAMES: uc.emu_stop()
    if DYNX:
        if CODE_BASE <= addr < CODE_END and (addr & 0xFFFF) == 0x4B:
            site = prev_addr[0]; tgt = int.from_bytes(uc.mem_read(PCSYM, 2), 'little')
            last = dyn_last.get(site)
            dyn_c['same' if last == tgt else ('first' if last is None else 'other')] += 1
            dyn_last[site] = tgt; dyn_sites[site] += 1
        prev_addr[0] = addr
    if ROUGH:
        c = cost(bytes(uc.mem_read(addr, size)))
    elif HW and HW != 'old':
        c, ex = TIMER.cost_m(bytes(uc.mem_read(addr, size)), uc.reg_read(UC_X86_REG_CX), jst[2] != addr, addr=addr,
                             cs=uc.reg_read(UC_X86_REG_CS), ds=uc.reg_read(UC_X86_REG_DS),
                             es=uc.reg_read(UC_X86_REG_ES), ss=uc.reg_read(UC_X86_REG_SS), regs=_treg)
        jst[2] = addr
    elif HW:
        c, ex, fl = cost_hw(bytes(uc.mem_read(addr, size)), uc.reg_read(UC_X86_REG_CX), jst[2] != addr)
        if addr != jst[1]:
            if jst[0]: c += jst[0]
            if (jst[0] or jst[3]) and addr & 1: c += 1
        jst[0] = ex; jst[1] = addr + size; jst[2] = addr; jst[3] = fl
    else:
        c, ex = cost_m(bytes(uc.mem_read(addr, size)), uc.reg_read(UC_X86_REG_CX), jst[2] != addr)
        if jst[0] and addr != jst[1]: c += jst[0]     # the jump before this one was taken
        jst[0] = ex; jst[1] = addr + size; jst[2] = addr
    st['cyc'] += c
    if RT:
        a_l = st['cyc'] // 256
        if a_l != rt['abs']: rt_lines_to(a_l)
        if rt_due() and not rt['pend'] and uc.reg_read(UC_X86_REG_EFLAGS) & 0x200:
            rt['pend'] = 1; uc.emu_stop()
    if STUBPROF and CODE_BASE <= addr < CODE_END and (addr & 0xFFFF) < 0x1110 and st['frame'] >= STUBPROF:
        stubprof[addr & 0xFFFF] += c; stubprof_n[addr & 0xFFFF] += 1
    # WSRUN_STUCK=cycles: a frame that takes more than that many (a loop
    # that does not end): where it is, and stop
    if STUCK and st['cyc'] - st.get('f0', 0) > STUCK:
        cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
        print('STUCK in frame %d at %04X:%04X (%s); Z80 pc %04X; trail %s' % (st['frame'], cs, ip, fname(addr),
            int.from_bytes(uc.mem_read(PCSYM, 2), 'little'), ' '.join('%s@%05X' % (n, a) for n, a in trail)))
        sys.stdout.flush()
        os._exit(3)
    # an instruction no interrupt gets into (a REP: Mednafen's V30MZ runs
    # all of it in one step, so a line interrupt waits that long in
    # nileswan-medem; the real CPU takes interrupts between its turns).
    # Unicorn comes here for every turn of a REP: the turns at one address
    if addr == rep_run[0]:
        rep_run[1] += c
    else:
        if rep_run[1] > 400:
            k = blk_name(rep_run[0])
            long_n[k] += 1
            if rep_run[1] > long_max[k]: long_max[k] = rep_run[1]
            if LONGX: long_hist[k, rep_run[1] // 500 * 500, st['frame'] // 100 * 100] += 1
        rep_run[0] = addr; rep_run[1] = c
    if CLIX:
        # WSRUN_CLI=1: stretches with interrupts off (cycles), by the
        # function they start in: how late a line interrupt can be served
        if uc.reg_read(UC_X86_REG_EFLAGS) & 0x200:
            if cli_st[0]:
                f0 = cli_st[1]
                cli_n[f0] += 1; cli_sum[f0] += cli_st[0]
                if cli_st[0] > cli_max[f0]: cli_max[f0] = cli_st[0]
                cli_st[0] = 0
        else:
            if not cli_st[0]: cli_st[1] = fname(addr)
            cli_st[0] += c
    ph = uc.mem_read(PROF, 1)[0]
    ph_c[ph] += c
    if ph == 2: di_c[fname(addr)] += c
    if ph == 7 and VIX: vi_c[fname(addr)] += c
    if CODE_BASE <= addr < CODE_END:
        i = bisect.bisect_right(blk_starts, addr) - 1
        if i >= 0 and addr < blk_info[i][0]:
            blk_c[blk_info[i][1]] += c
            if DUMPB: dump_n[addr] += 1
            if LINKX:
                b = bytes(uc.mem_read(addr - 2, 7))
                if b[2] == 0xE9 and b[5:7] == b'\x90\x90':
                    d = ((addr + 3 + (b[3] | b[4] << 8)) & 0xFFFF) - (addr & 0xFFFF)
                    if d > 0x7FFF: d -= 0x10000
                    if d < -0x8000: d += 0x10000
                    kind = 'plain' if b[0:2] == b'\x7E\x05' else 'guarded'
                    link_c[kind, 'rel8' if -128 <= d <= 127 else 'near'] += 1
                    link_sites[addr] += 1
                elif b[2] == 0xEA: link_c['plain' if b[0:2] == b'\x7E\x05' else 'guarded', 'far'] += 1
                elif b[2:4] == b'\xEB\x03' and b[4:7] == b'\x90\x90\x90': link_c['unlinked', '-'] += 1
            if MNEM:
                # WSRUN_MNEM: the translated blocks' instructions by kind
                code = bytes(uc.mem_read(addr, size))
                k = mn_cache.get(code)
                if k is None:
                    ins = next(md.disasm(code, 0), None)
                    k = mn_cache[code] = (ins.mnemonic + ' ' + ins.op_str) if ins else '?'
                    k = mn_cache[code] = mn_class(k)
                mn_c[k] += c
        else:
            o = addr & 0xFFFF
            if STUBX and 0x40 <= o < 0x1110: stub_n[o] += 1
            blk_c[next((n for lo, hi, n in STUBS if lo <= o < hi), 'unmapped')] += c
    fn_c[fname(addr)] += c
    if FOCUS and fname(addr) == FOCUS: focus_c[addr] += c
uc.hook_add(UC_HOOK_CODE, h_code)
# (WSRUN_WATCH=hex: the writes to that internal RAM byte, with the
# function and the frame)
if os.environ.get('WSRUN_WATCH'):
    _wa = int(os.environ['WSRUN_WATCH'], 16)
    def h_watch(uc, access, addr, size, value, ud):
        ip = (uc.reg_read(UC_X86_REG_CS) << 4) + uc.reg_read(UC_X86_REG_IP)
        r = lambda x: uc.reg_read(x)
        print('watch %04X = %02X at %s frame %d  es %04X si %04X di %04X bx %04X cx %04X ip %05X' % (addr, value & 255, fname(ip), st['frame'],
              r(UC_X86_REG_ES), r(UC_X86_REG_SI), r(UC_X86_REG_DI), r(UC_X86_REG_BX), r(UC_X86_REG_CX), ip))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_watch, None, _wa, _wa)
pending_keys = [0]
import os
FOCUS = os.environ.get('WSRUN_FOCUS'); focus_c = collections.Counter()
COUNT_AT = {syms[n]: n for n in ('drc_enter', 'event_step', 'drc_fast_reentry', 'drc_helper', 'gg_line_event', 'z80_step') + tuple(x for x in os.environ.get('WSRUN_COUNT', '').split(',') if x) if n in syms}
counts = collections.Counter(); di_c = collections.Counter()
blk_c = collections.Counter(); blk_starts = []; blk_info = []; last_tr = [None]
PSW = syms['psram_write']
STUBX = os.environ.get('WSRUN_STUBX'); stub_n = collections.Counter()
DYNX = os.environ.get('WSRUN_DYNX'); dyn_c = collections.Counter(); dyn_last = {}; dyn_sites = collections.Counter(); prev_addr = [0]
# WSRUN_STUBPROF=frame: from that frame, the cycles of each instruction of
# the stubs at the start of the code banks (printed at the end)
STUBPROF = int(os.environ.get('WSRUN_STUBPROF', '0')); stubprof = collections.Counter(); stubprof_n = collections.Counter()
def _stubprof_report():
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
    code = bytes(uc.mem_read(CODE_BASE, 0x1110)); fr = max(1, st['frame'] - STUBPROF)
    for lo, hi, nm in STUBS:
        tot = sum(v for k, v in stubprof.items() if lo <= k < hi)
        if tot < 100 * fr: continue
        print('stub %s: %.0f cycles a frame' % (nm, tot / fr))
        for ins in md.disasm(code[lo:hi], lo):
            if stubprof_n[ins.address]:
                print('  %04X %6.1f/f %6.1f cyc/f  %s %s' % (ins.address, stubprof_n[ins.address] / fr, stubprof[ins.address] / fr, ins.mnemonic, ins.op_str))
if STUBPROF:
    import atexit; atexit.register(_stubprof_report)
LINKX = os.environ.get('WSRUN_LINKX'); link_c = collections.Counter(); link_sites = collections.Counter()
DUMPB = os.environ.get('WSRUN_DUMPBLK'); dump_n = collections.Counter()
MNEM = os.environ.get('WSRUN_MNEM'); mn_c = collections.Counter(); mn_cache = {}
import re as _re
def mn_class(t):
    # the instruction with its operands generalised (numbers -> N)
    return _re.sub(r'0x[0-9a-f]+|\b\d+\b', 'N', t)
# the routines at the start of each code bank (drc_rt.c STUB_*)
STUBS = [(0x0000, 0x0020, 'EXIT'), (0x0020, 0x0040, 'HELPER'), (0x0040, 0x01E0, 'DYN'),
         (0x01E0, 0x0240, 'CRAM'), (0x0240, 0x0600, 'OUTI/OUTD'), (0x0600, 0x0730, 'LDI/LDD'), (0x0730, 0x0780, 'HCALL'),
         (0x0780, 0x0920, 'LINE'), (0x0920, 0x0AA0, 'CTL'), (0x0B80, 0x0BF8, 'MAP'),
         (0x0BF8, 0x0C48, 'VCNT'), (0x0C48, 0x0D20, 'PAIRS'), (0x0D20, 0x0DA0, 'NT'), (0x0DA0, 0x0E90, 'CLS'), (0x0E90, 0x0F70, 'TROW'), (0x0F70, 0x1010, 'OUTI/OUTD'), (0x1010, 0x1110, 'NTW')]
# (ggswan and smsswan: LDI's routines are at 1220h, and where the other
# builds have them, from 0640h, is the V counter's since the shorter LINE;
# at 0BF8h before)
if 'sg_line_entry' not in syms:
    STUBS = [s_ for s_ in STUBS if s_[2] != 'LDI/LDD'] + [(0x0600, 0x0640, 'OUTI/OUTD'), (0x0640, 0x0730, 'VCNT')]

# sfswan: WSRUN_TYPE="frame:text|frame:text" types on the SF-7000's keyboard
# (sf_keys, the matrix: as sftest's SF_TYPE; \n is CR), WSRUN_TEXT=1 prints
# the text screen with each report (the VRAM's name table: PSRAM bank 1)
SF_TYPE = os.environ.get('WSRUN_TYPE')
SF_MATRIX = ['1QAZ\0,KI8', '2WSX .LO9', '3EDC\0/;P0', '4RFV\0\0:@-', '5TGB\0\0][^', '6YHN\0\0\r\0\\', '7UJM']
SF_SHIFTED = dict(zip('!"#$%&\'()=<>?+*`{}~|', '123456789-,./;:@[]^\\'))
sf_typing = [None, 0, 0]
def sf_type(fr):
    for item in SF_TYPE.split('|'):
        f, _, text = item.partition(':')
        if int(f) == fr: sf_typing[:] = [text.replace('\\n', '\r'), 0, fr]
    if sf_typing[0] is None: return
    t = fr - sf_typing[2]
    rows = [0] * 7
    if t % 8 < 4:
        if sf_typing[1] >= len(sf_typing[0]): sf_typing[0] = None
        else:
            c = sf_typing[0][sf_typing[1]]; shift = False
            if c.islower(): c = c.upper(); shift = True
            if c in SF_SHIFTED: c = SF_SHIFTED[c]; shift = True
            for r, row in enumerate(SF_MATRIX):
                if c in row and c != '\0': rows[r] |= 1 << row.index(c)
            if shift: rows[6] |= 1 << 11
    elif t % 8 == 7 and sf_typing[0] is not None: sf_typing[1] += 1
    uc.mem_write(syms['sf_keys'], b''.join(v.to_bytes(2, 'little') for v in rows))
def sf_text():
    reg = uc.mem_read(syms['gg'], 8)
    text = (reg[1] & 0x10) and not (reg[0] & 2)
    cols = 40 if text else 32
    nt = (reg[2] & 15) << 10
    v = bytes(psram[1])[0xC000:]
    print('   screen (%s, registers %s):' % ('text' if text else 'not text', reg.hex()))
    for r in range(24):
        line = ''.join(chr(b) if 32 <= b < 127 else ('?' if b else ' ') for b in v[(nt + r * cols) & 0x3FFF:][:cols]).rstrip()
        if line: print('   %2d|%s' % (r, line))

def report(fr):
    if os.environ.get('WSRUN_TEXT'): sf_text()
    if CLIX:
        print('   interrupts off (cycles: longest, mean, times): ' + ', '.join('%s %d/%d/%d' % (n, cli_max[n], cli_sum[n] // cli_n[n], cli_n[n]) for n, _ in cli_max.most_common(8)))
        cli_n.clear(); cli_sum.clear(); cli_max.clear()
    tot = sum(v for k, v in ph_c.items() if k != 8) or 1
    print('frames %d-%d: %s  (busy %.1f k cycles a frame)' % (fr - EVERY + 1, fr, ' '.join('%s%02d' % (PH[k], 100 * v // tot) for k, v in sorted(ph_c.items()) if k != 8), tot / EVERY / 1000))
    print('   translated %d: %s' % (sum(tr_pcs.values()), ' '.join('%04X%s' % (p, '' if n == 1 else 'x%d' % n) for p, n in tr_pcs.most_common(12))))
    print('   ' + ', '.join('%s %d%%' % (n, 100 * c // tot) for n, c in fn_c.most_common(10)))
    if VIX:
        print('   VI: ' + ', '.join('%s %.1f%%' % (n, 100.0 * c / tot) for n, c in vi_c.most_common(16)))
        vi_c.clear()
    if FOCUS:
        g = collections.Counter()
        for a, c in focus_c.items(): g[a & ~15] += c
        print('   %s by 16 bytes (0.1%%): %s' % (FOCUS, ' '.join('%05X:%d' % (a, 1000 * c // tot) for a, c in g.most_common(20))))
        focus_c.clear()
    print('   calls a frame: ' + ', '.join('%s %.1f' % (n, c / EVERY) for n, c in counts.most_common()))
    counts.clear()
    print('   DI: ' + ', '.join('%s %.1f%%' % (n, 100 * c / tot) for n, c in di_c.most_common(10)))
    di_c.clear()
    print('   CD by block: ' + ', '.join('%s %.1f%%' % (k if isinstance(k, str) else '%04X' % k, 100 * c / tot) for k, c in blk_c.most_common(int(os.environ.get('WSRUN_TOP', '14')))))
    blk_c.clear()
    if MNEM:
        tm = sum(mn_c.values()) or 1
        print('   block code by instruction (%% of block code):')
        for k, v in mn_c.most_common(40): print('      %5.1f%%  %s' % (100 * v / tm, k))
        mn_c.clear()
    if SCRCHK:
        print('   scroll check: %d WS screens, %d with a line not as the list says (lines: X %d, Y %d)%s' % (scr['frames'], scr['badf'], scr['badx'], scr['bady'],
              '; the first at frame %d: X %d, Y %d lines, list of %d, squeezed %d' % scr['first'] if scr['first'] else ''))
        scr.update(frames=0, badf=0, badx=0, bady=0, first=None)
    DB = os.environ.get('WSRUN_DUMPBLK')
    if DB:
        # WSRUN_DUMPBLK=pc,pc...: the x86 code of those blocks, with counts
        for want in DB.split(','):
            for j, st in enumerate(blk_starts):
                if blk_info[j][1] == int(want, 16):
                    code = bytes(uc.mem_read(st, blk_info[j][0] - st))
                    print('   block %s at %05X, %d bytes' % (want, st, len(code)))
                    for i in md.disasm(code, st):
                        print('      %05X %7d  %s %s' % (i.address, dump_n[i.address], i.mnemonic, i.op_str))
        dump_n.clear()
    if 'drc_stat_op' in syms:
        import struct
        ops = struct.unpack('<16H', bytes(uc.mem_read(syms['drc_stat_op'], 32)))
        lns = struct.unpack('<16H', bytes(uc.mem_read(syms['drc_stat_op_lines'], 32)))
        prev = OPSPREV.get('ops', (0,) * 16), OPSPREV.get('lns', (0,) * 16)
        names = ['?', 'WRITE', 'OUT', 'IN', 'STEP', 'OUTI', 'OUTD', 'MAP', 'SYNC', 'PSG']
        print('   helpers a frame: ' + ', '.join('%s %.1f (%.1f lines)' % (names[k] if k < len(names) else k,
              ((ops[k] - prev[0][k]) & 0xFFFF) / EVERY, ((lns[k] - prev[1][k]) & 0xFFFF) / EVERY)
              for k in range(16) if (ops[k] - prev[0][k]) & 0xFFFF))
        OPSPREV['ops'], OPSPREV['lns'] = ops, lns
    if DYNX:
        tot = sum(dyn_c.values()) or 1
        print('   DYN a frame: %.0f; same target as last time at that exit %d%%, other %d%%, first %d%%; exits %d, top 10 take %d%%' % (tot / EVERY,
            100 * dyn_c['same'] // tot, 100 * dyn_c['other'] // tot, 100 * dyn_c['first'] // tot, len(dyn_sites),
            100 * sum(v for _, v in dyn_sites.most_common(10)) // max(1, sum(dyn_sites.values()))))
        dyn_c.clear(); dyn_sites.clear()
    if LINKX:
        tot = sum(link_c.values()) or 1
        print('   link jumps a frame: ' + ', '.join('%s/%s %.0f (%d%%)' % (k[0], k[1], v / EVERY, 100 * v // tot) for k, v in link_c.most_common()))
        print('   link sites run: %d, top 20 take %d%%' % (len(link_sites), 100 * sum(v for _, v in link_sites.most_common(20)) // max(1, sum(link_sites.values()))))
        link_c.clear(); link_sites.clear()
    if STUBX:
        nfr = max(1, EVERY)
        for lo, hi, nm in STUBS:
            if lo < 0x40 or not any(stub_n[a] for a in range(lo, hi)): continue
            tot = sum(stub_n[a] for a in range(lo, hi))
            print('   stub %s: %.0f instr a frame' % (nm, tot / nfr))
            if STUBX == 'all' or STUBX == nm:
                code = bytes(uc.mem_read(CODE_BASE + lo, hi - lo))
                for i in md.disasm(code, lo):
                    if stub_n[i.address]: print('      %04X %9.1f  %s %s' % (i.address, stub_n[i.address] / nfr, i.mnemonic, i.op_str))
        stub_n.clear()
    if long_max:
        print('   instructions over 400 cycles (longest, times): ' + ', '.join('%s %d/%d' % (n, m, long_n[n]) for n, m in long_max.most_common(8)))
    if LONGX and long_hist:
        print('   long REPs (routine, cycles, frames from: times): ' + ', '.join('%s %d+ @%d: %d' % (k[0], k[1], k[2], n) for k, n in sorted(long_hist.items())))
        long_hist.clear()
    long_n.clear(); long_max.clear()
    ph_c.clear(); fn_c.clear(); tr_pcs.clear()
    sys.stdout.flush()

# a HLT: an interrupt would come (vertical blank: frame credit; the end of
# the WS screen: the frame shown)
FC, FW, VB = syms['frame_credit'], syms['frame_waiting'], syms['vblanks']
DUMP = os.environ.get('WSRUN_DUMP'); dumped = set()
cs, ip = syms['_start'] >> 4, syms['_start'] & 15   # (crt0: stack 0000:4000, data)
# WSRUN_STACK=hex address (the end of the C data, from the ELF's symbols):
# how far down the stack went, at the end (the memory between is filled
# with A5h before the start)
STACK_END = int(os.environ['WSRUN_STACK'], 16) if os.environ.get('WSRUN_STACK') else 0
if STACK_END: uc.mem_write(STACK_END, b'\xA5' * (0x3E00 - STACK_END))
uc.mem_write(0x3EFC, b'\0\0\0\0')
uc.reg_write(UC_X86_REG_SS, 0); uc.reg_write(UC_X86_REG_SP, 0x3EFC)
uc.reg_write(UC_X86_REG_DS, 0); uc.reg_write(UC_X86_REG_ES, 0)
uc.reg_write(UC_X86_REG_CS, cs)
def rt_inject(cs, ip):
    m = rt_due()
    b = 7 if m & 0x80 else 6 if m & 0x40 else 4
    if RTLOSE and b == 6 and ports[0xB4] & 0x10: rt['stuck'] = 1
    # (WSRUN_SHOTV=1: a shot at every VBlank, numbered by the WS screen:
    # what the screen held as it ended)
    if b == 6 and SHOT and os.environ.get('WSRUN_SHOTV') and st['frame'] >= int(os.environ.get('WSRUN_SHOTV')):
        rt['scr'] = rt.get('scr', 0) + 1
        open('%s_%05d.wsd' % (SHOT, rt['scr']), 'wb').write(bytes(uc.mem_read(0, 0x10000)) + bytes(ports))
    v = (ports[0xB0] & 0xF8) + b
    vec = bytes(uc.mem_read(v * 4, 4))
    fl = uc.reg_read(UC_X86_REG_EFLAGS) & 0xFFFF
    sp = uc.reg_read(UC_X86_REG_SP); ss = uc.reg_read(UC_X86_REG_SS)
    for w in (fl, cs, ip):
        sp = (sp - 2) & 0xFFFF
        uc.mem_write((ss << 4) + sp, w.to_bytes(2, 'little'))
    uc.reg_write(UC_X86_REG_SP, sp)
    uc.reg_write(UC_X86_REG_EFLAGS, uc.reg_read(UC_X86_REG_EFLAGS) & ~0x300)
    uc.reg_write(UC_X86_REG_CS, vec[2] | vec[3] << 8)
    uc.reg_write(UC_X86_REG_IP, vec[0] | vec[1] << 8)
    st['cyc'] += 32
    if RTLOG:
        print('RT frame %d line %d: %s (from %s)' % (st['frame'], (st['cyc'] // 256) % rt_total(), 'HBLANK TIMER' if b == 7 else 'VBLANK' if b == 6 else 'LINE %d' % ports[3], fname((cs << 4) + ip)))
if RTLOG:
    def h_fw(uc, access, addr, size, value, ud):
        print('RT frame %d line %d: frame_waiting = %d in %s' % (st['frame'], (st['cyc'] // 256) % rt_total(), value & 255,
              fname((uc.reg_read(UC_X86_REG_CS) << 4) + uc.reg_read(UC_X86_REG_IP))))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_fw, begin=FW, end=FW)
start = (cs << 4) + ip
while st['frame'] < FRAMES:
    try:
        uc.emu_start(start, 0xFFFFFFFF)
    except UcError as e:
        cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
        raise SystemExit('%s at %04X:%04X (%s) frame %d; trail %s' % (e, cs, ip, fname((cs << 4) + ip), st['frame'], ' '.join('%s@%05X' % (n, a) for n, a in trail)))
    if st['frame'] >= FRAMES: break
    cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
    a = (cs << 4) + ip
    if remap_pend[0]:
        # (an interrupt asked for at the OUT that moves the window is
        # taken now too: its mark left set, no other was ever asked for -
        # zxswan with a .z80 of version 2 waited for a VBlank for ever)
        remap_pend[0] = 0; remap(); start = a
        if not (RT and rt['pend']): continue
    if RT and rt['pend']:
        rt['pend'] = 0
        start = a
        # (the run stopped before the instruction at a, and its hook is
        # called again when it goes on, now or after the interrupt:
        # gg_run_frame's first one was counted as two frames - Arkanoid,
        # one frame in 450, patch 547)
        if a == FRAME: st['frame_again'] = 1
        if rt_due() and uc.reg_read(UC_X86_REG_EFLAGS) & 0x200:
            rt_inject(cs, ip)
            start = (uc.reg_read(UC_X86_REG_CS) << 4) + uc.reg_read(UC_X86_REG_IP)
        continue
    if uc.mem_read(a - 1, 1)[0] == 0xF4:   # HLT
        if DUMP:
            # WSRUN_DUMP=dir: the Game Gear RAM (8000h) at every 50th
            # Game Gear frame (gg.frame), to compare two builds
            gf = int.from_bytes(uc.mem_read(syms['gg'] + KEYOFF, 4), 'little')
            if gf % 50 == 0 and gf not in dumped:
                dumped.add(gf)
                open('%s/ram%05d.bin' % (DUMP, gf), 'wb').write(bytes(uc.mem_read(0x8000, 0x2000)))
                # the Game Gear VRAM as the game sees it: the WS tiles with the
                # deferred writes (pending log, then the one filling) applied
                vr = bytearray(uc.mem_read(0x4000, 0x4000))
                r16 = lambda a: int.from_bytes(uc.mem_read(a, 2), 'little')
                def apply(a, e):
                    while a < e:
                        ea = r16(a); n = uc.mem_read(a + 2, 1)[0]
                        for k in range(n): vr[(ea + k) & 0x3FFF] = uc.mem_read(a + 3 + k, 1)[0]
                        a += 3 + n
                ps = r16(syms['pend_start'])
                if ps: apply(ps, r16(syms['pend_top']))
                apply(r16(syms['log_start']), r16(syms['drc_st'] + 304))
                open('%s/vram%05d.bin' % (DUMP, gf), 'wb').write(bytes(vr))
        if SHOT:
            # WSRUN_SHOT=prefix: the internal RAM and the ports at every
            # EVERY-th frame, for wsshot.py (the WS screen they make)
            gf = st['frame']
            if gf and gf % EVERY == 0 and gf not in shot:
                shot.add(gf)
                open('%s_%05d.wsd' % (SHOT, gf), 'wb').write(bytes(uc.mem_read(0, 0x10000)) + bytes(ports))
        if RT:
            if not uc.reg_read(UC_X86_REG_EFLAGS) & 0x200:
                raise SystemExit('HLT with interrupts off at %04X:%04X' % (cs, ip))
            n = 0
            while not rt_due():
                st['cyc'] = (st['cyc'] // 256 + 1) * 256
                rt_lines_to(st['cyc'] // 256); n += 1
                if n > 1000: raise SystemExit('HLT: no interrupt enabled comes (B2 %02X, 03 %02X)' % (ports[0xB2], ports[3]))
            rt_inject(cs, ip)
            start = (uc.reg_read(UC_X86_REG_CS) << 4) + uc.reg_read(UC_X86_REG_IP)
            continue
        uc.mem_write(FC, (7547 * 2).to_bytes(2, 'little'))
        uc.mem_write(FW, b'\0')
        if 'pal_wait' in syms and uc.mem_read(syms['pal_wait'], 1)[0]:
            # (as the line interrupt: the colors of the frame presented)
            pp = bytes(uc.mem_read(syms['pal_pend'], 64))
            uc.mem_write(0xFE00, pp)
            uc.mem_write(0xFF00, pp[32:])
            uc.mem_write(syms['pal_wait'], b'\0')
        if CLIX: uc.mem_write(syms['pend_start'], b'\0\0')   # (as if the line interrupt had written the log: not in VRAM here)
        uc.mem_write(VB, bytes([(uc.mem_read(VB, 1)[0] + 1) & 255]))
        st['cyc'] += 256 * 8
        start = a
        continue
    raise SystemExit('stopped at %04X:%04X (%s)' % (cs, ip, fname(a)))
import zlib as _z
print('Z80: pc %04X  work RAM %08X  video RAM %08X  bank 0 from C000h %08X  bank 0 %08X  state file %s' % (int.from_bytes(uc.mem_read(PCSYM, 2), 'little'), _z.crc32(bytes(uc.mem_read(0x8000, 0x2000))), _z.crc32(bytes(uc.mem_read(0x4000, 0x4000))), _z.crc32(bytes(psram[0].raw[0xC000:])), _z.crc32(bytes(psram[0].raw)), len(state_file[0]) if state_file[0] is not None else 'none'))
if STATE_F and state_file[0] is not None: open(STATE_F, 'wb').write(bytes(state_file[0]))
if STACK_END:
    m = bytes(uc.mem_read(STACK_END, 0x3E00 - STACK_END))
    low = next((i for i, v in enumerate(m) if v != 0xA5), len(m))
    print('stack: down to %04X (%d bytes used of the %d between %04X and 4000h)' % (STACK_END + low, 0x4000 - STACK_END - low, 0x4000 - STACK_END, STACK_END))
# (WSRUN_DUMPRAM=file: PSRAM bank 0 at the end - sfswan's and zxswan's Z80 memory)
if os.environ.get('WSRUN_DUMPRAM'):
    open(os.environ['WSRUN_DUMPRAM'], 'wb').write(bytes(psram[0].raw))
    open(os.environ['WSRUN_DUMPRAM'] + '.wsd', 'wb').write(bytes(uc.mem_read(0, 0x10000)) + bytes(ports))
if pf_file[0] is not None:
    print('profile file:'); print(pf_file[0].decode('latin-1'))
if bench_file[0] is not None:
    print('bench file:'); print(bench_file[0].decode('latin-1'))
