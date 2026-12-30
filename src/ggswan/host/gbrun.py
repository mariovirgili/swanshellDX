#!/usr/bin/env python3
"""Runs the WS build of gbswan (build/gbswan.elf) in Unicorn from its entry
point, with a Game Boy ROM: the SD card calls (f_mount, f_open, f_read,
f_close) answered here, the cartridge's windows on PSRAM and SRAM banks,
the WonderSwan's line counter with its vertical blank and line interrupts,
and the WonderSwan Color's picture in the 2 bits a pixel color mode drawn
line by line with the registers each line had.
usage: gbrun.py build/gbswan.elf rom.gb frames [out-prefix] [keys "frame:hex,..."]
  frames: WonderSwan frames (75.47 a second) to run
  out-prefix: PREFIX-NNNN.ppm of the frames in GBRUN_SHOTS (default: the last)
  keys: what ws_keypad_scan returns (Y1-Y4 001 002 004 008, X1-X4 010 020
        040 080, START 200, A 400, B 800), held from that frame on
Environment: GBRUN_FHASH_CGB=1 with GBRUN_FHASH=file on gbcswan appends
  CRCs of bank 1 (patterns + represented attributes), BG and OBJ palettes,
  all WRAM banks in order (0..7), and I/O. Default columns are unchanged.
GBRUN_GBTIME=1 (frames, the keys' frames and GBRUN_PROF_FROM
are Game Boy frames: the same game at any speed of the plugin, for
comparing builds)  GBRUN_SOUND=file.wav (what the WonderSwan's sound registers
would play, as they are at each frame's end: squares from the wave tables,
the noise as white noise at its volume: for the notes, not the timbre)
GBRUN_TEXT=1 (the Game Boy's background map as text at the
end)  GBRUN_SHOTS=n,n,...  GBRUN_LINE=instructions a line (default
80: about 256 cycles; only how fast the plugin seems depends on it)
GBRUN_CYCLES=1: count V30MZ cycles (Mednafen's costs, as wsrun.py) in
place of instructions: slow, for measuring.
GBRUN_HW=1: the cycles as the console takes them (v30mz_timer.py: the
fetches, the decoder and the execution a cycle at a time, fitted to
ggswan's long bench on the console - patch 521; as wsrun.py's WSRUN_HW=1),
and what is to be believed for speed; GBRUN_HW=old: the estimate before it
(wsrun.py's cost_hw: a sum by instruction, 6% short on that bench).
GBRUN_FAST=1 with it: the cartridge's ports without their wait.
GBRUN_KIND=1 with it: the cycles of the translated code and of its routines
by what they go on (fetching, accesses, jumps, the cycle count, N) - a
split of cost_hw's sum: it is counted as GBRUN_HW=old. GBRUN_WRT=1: the addresses the
routines s_wrt and s_rd are called for. GBRUN_BLKREG=pc (hex): the Game Boy
registers at each entry of the block translated for that address. GBRUN_REGCMP=1
(an image, at the end: the segments every region has, each region's against
the plugin's own - the runs of bytes that differ, the long ones listed: a
block one region has not; and every region's table: its places into the
last segment). GBRUN_OAMSAME=1: how many times
the sprites are rebuilt with the OAM unchanged. GBRUN_FS=n: the menu's
FRAMESKIP as n (1: AUTO) from the first Game Boy frame, and at the end
how many frames had their picture left out.
GBRUN_LAND=file (with GBRUN_HW): every place a jump, a call or a return
lands on outside the translated code, with how often, from GBRUN_PROF_FROM
- for gbpar.py, which says where the assembly's stretches are better
started at an even or an odd address. GBRUN_LONGJ=1: the conditional jumps
the assembler made long (gbrelax.py) that are come to, with how often and
how often their short jump is taken.
Prints, at the end and every 75 frames: Game Boy frames shown, and
instructions (or cycles) run a Game Boy frame; with GBRUN_CYCLES, where
the cycles went."""
import sys, os, ctypes
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *

ELF, ROM, FRAMES = sys.argv[1], sys.argv[2], int(sys.argv[3])
OUT = sys.argv[4] if len(sys.argv) > 4 else None
import zlib, collections
FHASH = open(os.environ['GBRUN_FHASH'], 'w') if os.environ.get('GBRUN_FHASH') else None
KEYS = dict((int(k.split(':')[0]), int(k.split(':')[1], 16)) for k in sys.argv[5].split(',')) if len(sys.argv) > 5 and sys.argv[5] else {}
SHOTS = set(int(x) for x in os.environ.get('GBRUN_SHOTS', str(FRAMES - 1)).split(',') if x)
LINE_INSNS = int(os.environ.get('GBRUN_LINE', '80'))
HW = os.environ.get('GBRUN_HW') or ''     # GBRUN_HW=1: the cycles as the console takes them (v30mz_timer.py), old: wsrun.py's cost_hw; not Mednafen's
if HW and os.environ.get('GBRUN_KIND'): HW = 'old'     # (the split by kind is cost_hw's)
TIMER = None
if HW and HW != 'old':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import v30mz_timer
    TIMER = v30mz_timer.V30MZTimer(rom_16bit=True, rom_wait=0, sram_wait=0, io_wait=0)
CYCLES = bool(os.environ.get('GBRUN_CYCLES')) or bool(HW)
# GBRUN_HW_FROM=n (with GBRUN_GBTIME and GBRUN_HW or GBRUN_CYCLES): the
# cycles counted only from Game Boy frame n on, instructions until then -
# many times faster up to a place far into a game, where the measuring
# starts (GBRUN_PROF_FROM at n or later). The game's state at a Game Boy
# frame does not depend on how fast the plugin runs. Until then a line is
# 3,000 instructions, not GBRUN_LINE's: the plugin as on a console forty
# times as fast, each of the game's frames done in one of the WS's.
HW_FROM = int(os.environ.get('GBRUN_HW_FROM', '0')) if CYCLES else 0
PRE_INSNS = 3000
cyc_on = [CYCLES and not HW_FROM]
UNIT = 'cycles' if CYCLES else 'instructions'
GBTIME = bool(os.environ.get('GBRUN_GBTIME'))   # frames, keys, GBRUN_PROF_FROM count Game Boy frames
PROF_FROM = int(os.environ.get('GBRUN_PROF_FROM', '0'))    # (the cycles counted by function from this frame on)
prof_gb0 = [0]

f = ELFFile(open(ELF, 'rb'))
uc = Uc(UC_ARCH_X86, UC_MODE_16)
psram = [ctypes.create_string_buffer(0x10000) for _ in range(256)]   # (16 MiB; 8 until patch 494: an image for a game of 4 MiB has the ROM banks' mask FFh)
# GBRUN_NOISE=seed: the PSRAM banks 44h-6Fh hold noise at the start, as the
# console's may (gbcswan's dynamic regions take them, patch 543)
if os.environ.get('GBRUN_NOISE'):
    import random as _rnd
    _r = _rnd.Random(int(os.environ['GBRUN_NOISE']))
    for _b in range(0x44, 0x70): psram[_b].raw = bytes(_r.getrandbits(8) for _ in range(0x10000))
sram = [ctypes.create_string_buffer(0x10000) for _ in range(8)]
iram = ctypes.create_string_buffer(0x10000)
uc.mem_map_ptr(0, 0x10000, 7, ctypes.addressof(iram))
uc.mem_map_ptr(0x100000, 0x10000, 7, ctypes.addressof(iram))
# the linear area: the PSRAM banks ((port C0h << 4) | n) & the ROM banks' mask
# (port E4h: 1Fh as the menu leaves it, so 10h-1Fh; 7Fh from patch 383)
SEG_MASK = [0x7E1F]
# GBRUN_IMAGE=file.wsc: a .wsc of tools/gb2wsc in the PSRAM as the menu's
# bootstub loads one: at the end of the next power of two (an image of
# 6 MiB from bank 20h), the ROM banks' mask that power's banks less one;
# the plugin's code from the .elf as ever
# GBRUN_MASK=7F: the plugin started with that mask (the builder of an
# image for a game of 4 MiB: gb_main.c, lin_move)
IMAGE = open(os.environ['GBRUN_IMAGE'], 'rb').read() if os.environ.get('GBRUN_IMAGE') else None
if os.environ.get('GBRUN_MASK'): SEG_MASK[0] = 0x7E00 | int(os.environ['GBRUN_MASK'], 16)
if IMAGE:
    assert len(IMAGE) >= 0x80000 and not (len(IMAGE) & 0xFFFF), 'an image of 512 KiB or more, whole banks'
    sp_ = 8
    while sp_ < len(IMAGE) >> 16: sp_ *= 2
    SEG_MASK[0] = 0x7E00 | (sp_ - 1)
    for b_ in range(len(IMAGE) >> 16):
        ctypes.memmove(psram[sp_ - (len(IMAGE) >> 16) + b_], IMAGE[b_ << 16:(b_ + 1) << 16], 0x10000)
lin_now = {}
# (port C0h: the linear area's 1 MiB - 3Fh as the menu leaves it; an image's
# regions move it, GB-AOT.md)
C0 = [0x3F]
# GBRUN_COLD=1: an image started as the console starts it (the menu's
# bootstub, src/bootstub: launch_ram_asm.s) and not as the tools do, with
# the cartridge's banks as its logic has them (fpga/rtl/nileswan.sv of
# 49bitcat/nileswan). The three windows' bank registers are FFFFh and port
# C0h, written FFh, reads 3Fh (six bits); the mask's word is 0E00h | the
# ROM banks' (the windows under the mask until the plugin takes it off
# them). A bank index has 9 bits - the linear area's is port C0h's low
# five and the segment - and 256-511 are no PSRAM (read as 90h here; the
# cartridge has its boot ROM and the SPI's buffer at three of them). Every
# PSRAM bank the image is not loaded at holds what was left there (noise
# here, GBRUN_COLD=seed), the internal RAM is clear and the plugin's code
# is the image's own copy, not the .elf's.
COLD = os.environ.get('GBRUN_COLD')
openbus = ctypes.create_string_buffer(b'\x90' * 0x10000, 0x10000)
if COLD:
    import random
    rnd_ = random.Random(int(COLD))
    for b_ in range(256):
        if not IMAGE or not (sp_ - (len(IMAGE) >> 16) <= b_ < sp_):
            ctypes.memmove(psram[b_], rnd_.randbytes(0x10000), 0x10000)
    SEG_MASK[0] = 0x0E00 | (SEG_MASK[0] & 0x1FF)
    print('GBRUN_COLD: port C0h 3Fh, the windows FFFFh, the mask %04Xh, noise in the banks not loaded' % SEG_MASK[0])
def bank9(v, use_mask):
    """(a window's bank index: 9 bits, under the ROM banks' mask if its bit of the mask's word says so)"""
    v &= 0x1FF
    if use_mask: v &= SEG_MASK[0] & 0x1FF
    return v
def ps9(i): return psram[i] if i < 256 else openbus
def LB9(n): return ((C0[0] << 4) | n) & SEG_MASK[0] & 0x1FF
def LB(n): return LB9(n) & 255   # the PSRAM bank of the linear area's segment n000h
def lin_map():
    for seg in range(4, 16):
        b = ps9(LB9(seg)) if COLD else psram[LB(seg)]
        if lin_now.get(seg) is b: continue
        if seg in lin_now: uc.mem_unmap(seg << 16, 0x10000)
        # read and run only: on the cartridge a write to the linear area does nothing
        # (hw_test on a WonderSwan, 2026-11-16); here it stops the run, to be found
        uc.mem_map_ptr(seg << 16, 0x10000, 7 if os.environ.get('GBRUN_LINW') else 5, ctypes.addressof(b))
        lin_now[seg] = b
lin_map()
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS' and not (COLD and IMAGE):
        uc.mem_write(s['sh_addr'] & 0xFFFFF, s.data())
# (A function the linker dropped keeps its name, in an empty section at
# FFFF0000h: no symbol here. A hook by name on one - f_mkdir's, below -
# was at linear F0000h and fired whenever an instruction of a function
# that lies across the two segments of the plugin started there: the
# function "returned" from its middle. Patch 540: it took two tries at a
# new function for the translator to see that the plugin was right.)
_sec_empty = [s['sh_size'] == 0 for s in f.iter_sections()]
def _dropped(y):
    sh = y['st_shndx']
    return isinstance(sh, int) and y['st_size'] and sh < len(_sec_empty) and _sec_empty[sh]
syms = {}
for y in f.get_section_by_name('.symtab').iter_symbols():
    if _dropped(y): continue
    syms.setdefault(y.name, y['st_value'] & 0xFFFFF)

# gbcswan's map (src/ggswan/gbc/core/gb_map.h) or gbswan's: the Game
# Boy's memory as the Game Boy has it, from the internal RAM
GBC = 'gbv_map88' in syms
def gbmem(m):
    """(video 8000h-9FFFh, work C000h-DFFFh, OAM, high RAM FF80h-FFFEh, I/O FF00h-FF7Fh)"""
    if not GBC:
        return m[0x2000:0x4000], m[0x6000:0x8000], m[0x9E00:0x9EA0], m[0x9F80:0x9FFF], m[0x9F00:0x9F80]
    v = bytearray(0x2000)
    for n in range(0x1800):
        v[n] = m[0x4000 + 2 * n - (n & 1)]
    for i in range(0x400):
        v[0x1800 + i] = m[0x1800 + 2 * i]
        v[0x1C00 + i] = m[0x2800 + 2 * i]
    w = m[0xD000:0xF000]
    if 'gbc_wmap' in syms and m[syms['gbc_wmap'] & 0xFFFF]:
        # (the work RAM's banks mapped: D000h-DFFFh in SRAM bank 0, gbf_hw.c)
        n = m[syms['gbc_svbk'] & 0xFFFF] or 1
        w = bytes(m[0xD000:0xE000]) + sram[0].raw[0x8000 + (n - 1) * 0x1000:0x9000 + (n - 1) * 0x1000]
    return bytes(v), w, m[0x0E00:0x0EA0], m[0x0F80:0x0FFF], m[0x0F00:0x0F80]

def gbc_extra(m, g):
    # The map high bytes only retain bits 0..3, 5 and 6 of CGB attributes.
    v1 = bytearray(0x2000)
    v1[:0x1800:2] = m[0x8000:0xB000:4]
    v1[1:0x1800:2] = m[0x8001:0xB000:4]
    hi = m[0x1801:0x2000:2] + m[0x2801:0x3000:2]
    v1[0x1800:] = bytes(((b >> 1) & 0x67) | ((b >> 2) & 8) for b in hi)
    def sym(name, length=1):
        a = syms[name] & 0xFFFF
        return m[a:a+length]
    if sym('gbc_wmap')[0]:
        banks = sram[0].raw[0x8000:0xF000]
    else:
        banks = bytearray(psram[0x42 ^ m[0xFDAE]].raw[:0x7000])     # (GB_WRAMX_BANK; drc_ps_x, gb_drc.h)
        i = ((sym('gbc_svbk')[0] or 1) - 1) * 0x1000
        banks[i:i+0x1000] = g[1][0x1000:]
    return v1, sym('gbc_bcp', 64), sym('gbc_ocp', 64), bytes(g[1][:0x1000]) + bytes(banks), g[4]

def sprite_oam_base(m):
    # gbv_sprites_asm can read the OAM snapshot from mid-frame.
    base = 0x0E00 if GBC else 0x9E00
    hi = m[syms['gbv_oam_hi'] & 0xFFFF] if 'gbv_oam_hi' in syms else 0
    return (base + (hi << 8)) & 0xFFFF

# where the plugin's HLT instructions are (Unicorn stops after one, and
# stops elsewhere too: a byte F4h before the stop is not enough to tell)
import capstone
_md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
HLTS = set()
for y in f.get_section_by_name('.symtab').iter_symbols():
    if y['st_info']['type'] == 'STT_FUNC' and y['st_size']:
        a0 = y['st_value'] & 0xFFFFF
        for ins in _md.disasm(bytes(uc.mem_read(a0, y['st_size'])), a0):
            if ins.mnemonic == 'hlt': HLTS.add(ins.address)
if 'gb_run' in syms:
    for ins in _md.disasm(bytes(uc.mem_read(syms['gb_run'], 16)), syms['gb_run']):
        if ins.mnemonic == 'hlt': HLTS.add(ins.address)
rom = open(ROM, 'rb').read()
path = b'/GAME.GB\0'
for b in sram: ctypes.memmove(ctypes.addressof(b) + 0xE0, path, len(path))
ports = bytearray(256)
ports[0xA0] = 0x86
win = {}
bank = {'ram': 0, 'rom0': 0, 'rom1': 0}
if COLD:
    bank = {'ram': 0xFFFF, 'rom0': 0xFFFF, 'rom1': 0xFFFF}
    for p_ in (0xC1, 0xC2, 0xC3, 0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5): ports[p_] = 0xFF
ipc = ctypes.create_string_buffer(0x10000)
def set_win(base, buf):
    if win.get(base) is buf: return
    if base in win: uc.mem_unmap(base, 0x10000)
    uc.mem_map_ptr(base, 0x10000, 7, ctypes.addressof(buf)); win[base] = buf
def remap():
    if COLD:
        m_ = SEG_MASK[0]
        if ports[0xCE] & 1: set_win(0x10000, ps9(bank9(bank['ram'], m_ & 0x800)))
        else:
            r_ = bank['ram'] & 0xF
            if m_ & 0x800: r_ &= m_ >> 12
            # (0-7 the SRAM; 14 the IPC's, 15 the SPI's: here one bank for all the others)
            set_win(0x10000, sram[r_] if r_ < 8 else ipc)
        set_win(0x20000, ps9(bank9(bank['rom0'], m_ & 0x200)))
        set_win(0x30000, ps9(bank9(bank['rom1'], m_ & 0x400)))
        return
    set_win(0x10000, psram[bank['ram'] & 255] if ports[0xCE] & 1 else sram[bank['ram'] & 7])
    set_win(0x20000, psram[bank['rom0'] & 255])
    set_win(0x30000, psram[bank['rom1'] & 255])
remap()

st = {'line': 0, 'frame': 0, 'keys': 0, 'gbframes': 0, 'work': 0, 'pend': 0, 'fail': None, 'halted': False}
BANKPORT = {0xC1: 'ram', 0xC2: 'rom0', 0xC3: 'rom1', 0xD0: 'ram', 0xD2: 'rom0', 0xD4: 'rom1'}
def h_in(uc, port, size, _):
    port &= 0xFF
    if port == 0x02:
        # (the line counter is read to wait for a time: not counting cycles, a line ends here, or the wait would be all that is run)
        if not cyc_on[0]: uc.emu_stop()
        return st['line']
    if port == 0xB5:
        k = st['keys']; g = ports[0xB5]
        return (g & 0xF0) | (k & 15 if g & 0x10 else 0) | ((k >> 4) & 15 if g & 0x20 else 0) | ((k >> 8) & 15 if g & 0x40 else 0)
    if port == 0xB4: return st['pend']
    if port == 0xE4: return SEG_MASK[0] if size == 2 else SEG_MASK[0] & 0xFF   # (7E1Fh at the start, as read on the cartridge)
    if port == 0xC0 and size == 1: return C0[0]
    v = ports[port]
    return v | ports[(port + 1) & 0xFF] << 8 if size == 2 else v
def h_out(uc, port, size, value, _):
    for i in range(size):
        p = (port + i) & 255; v = (value >> (8 * i)) & 255
        if p == 0xB6:
            st['pend'] &= ~v; continue
        ports[p] = v
        if p == 0xC0:
            if v != C0[0]: st['c0_moves'] = st.get('c0_moves', 0) + 1
            if COLD: v &= 0x3F; ports[p] = v
            C0[0] = v; lin_map()
        if p in (0xC1, 0xC2, 0xC3, 0xD0, 0xD2, 0xD4):
            bank[BANKPORT[p]] = (bank[BANKPORT[p]] & 0xFF00) | v
            # (C1h-C3h are the low bytes of D0h, D2h, D4h: one register read back either way)
            ports[{0xC1: 0xD0, 0xC2: 0xD2, 0xC3: 0xD4, 0xD0: 0xC1, 0xD2: 0xC2, 0xD4: 0xC3}[p]] = v
        elif p in (0xD1, 0xD3, 0xD5):
            k = BANKPORT[p - 1]; bank[k] = (bank[k] & 0xFF) | v << 8
    if 0xC0 <= (port & 0xFF) <= 0xD5: remap()
    if (port & 0xFF) in (0xE4, 0xE5):
        SEG_MASK[0] = ports[0xE4] | ports[0xE5] << 8; lin_map()
        if COLD: remap()
uc.hook_add(UC_HOOK_INSN, h_in, None, 1, 0, UC_X86_INS_IN)
if os.environ.get('GBRUN_STREQ') == '0' and 'gb_emulate' in syms:
    uc.hook_add(UC_HOOK_CODE, lambda uc_, a_, s_, d_: uc_.mem_write(syms['st_req'], b'\x01'), None, syms['gb_emulate'], syms['gb_emulate'])
# GBRUN_DUMPW=file: the Game Boy's work RAM (C000h-DFFFh) at the end
if os.environ.get('GBRUN_DUMPW'):
    import atexit
    atexit.register(lambda: open(os.environ['GBRUN_DUMPW'], 'wb').write(gbmem(iram.raw)[1]))
# GBRUN_STEPPC=1: the Game Boy PCs the interpreter (gb_step) ran, at the end
STEPPC = {}
if os.environ.get('GBRUN_STEPPC'):
    def h_step(uc, a, sz, ud):
        g = syms['gb'] & 0xFFFF
        pc = int.from_bytes(uc.mem_read(g + 10, 2), 'little')
        if 0x4000 <= pc < 0x8000: pc |= int.from_bytes(uc.mem_read(g + 16, 2), 'little') << 16   # (the second area: its bank before the address)
        STEPPC[pc] = STEPPC.get(pc, 0) + 1
    uc.hook_add(UC_HOOK_CODE, h_step, None, syms['gb_step'], syms['gb_step'])
    import atexit
    atexit.register(lambda: print('gb_step PCs:', ' '.join('%04X:%d' % kv for kv in sorted(STEPPC.items(), key=lambda kv: -kv[1])[:int(os.environ['GBRUN_STEPPC']) if int(os.environ['GBRUN_STEPPC']) > 1 else 40])))
uc.hook_add(UC_HOOK_INSN, h_out, None, 1, 0, UC_X86_INS_OUT)

def retf(pop=0):
    sp = uc.reg_read(UC_X86_REG_SP)
    ip, cs = int.from_bytes(uc.mem_read(sp, 2), 'little'), int.from_bytes(uc.mem_read(sp + 2, 2), 'little')
    uc.reg_write(UC_X86_REG_SP, sp + 4 + pop)
    uc.reg_write(UC_X86_REG_CS, cs); uc.reg_write(UC_X86_REG_IP, ip)
rom_pos = [0]
cur_file = [None, None]
def h_sd(uc, addr, size, name):
    ax = uc.reg_read(UC_X86_REG_AX)
    if name == 'f_open':
        # (the ROM, or the state's file: GBRUN_STFILE=file is the card's .st0, read if it is there and written)
        path = bytes(uc.mem_read(uc.reg_read(UC_X86_REG_DX), 260)).split(b'\0')[0]
        mode = uc.reg_read(UC_X86_REG_CX) & 0xFF
        if not path:
            # (no path: an image of tools/gb2wsc.py has none - FatFs's volume let go)
            uc.reg_write(UC_X86_REG_AX, 12); retf(); return      # FR_NOT_ENABLED
        if len(path) > 4 and path.lower()[-4:-1] == b'.pf':
            # (PROFILER SAVE: printed when closed)
            cur_file[0] = bytearray(); cur_file[1] = '-'
        elif path.upper().startswith(b'/NILESWAN/DYN/'):
            # (GBRUN_DYNDIST=file: the card's /NILESWAN/DYN/ .dyn, the one that comes with SwanShellDX: read only)
            ddf = os.environ.get('GBRUN_DYNDIST')
            if not ddf or not os.path.exists(ddf) or mode & 0x02:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return      # FR_NO_FILE
            cur_file[0] = bytearray(open(ddf, 'rb').read()); cur_file[1] = None
            print('SD: %s opened, %d bytes' % (path.decode('latin1'), len(cur_file[0])))
        elif path.lower().endswith(b'.dyn'):
            # (GBRUN_DYNFILE=file: the card's .dyn, read if it is there, written when closed)
            dyf = os.environ.get('GBRUN_DYNFILE')
            if not dyf or (not os.path.exists(dyf) and not (mode & 0x10)):
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return      # FR_NO_FILE
            cur_file[0] = bytearray(open(dyf, 'rb').read()) if os.path.exists(dyf) else bytearray()
            cur_file[1] = dyf if mode & 0x02 else None
            print('SD: %s opened, mode %02X, %d bytes' % (path.decode('latin1'), mode, len(cur_file[0])))
        elif path.lower().endswith(b'.cfg'):
            # (the menu's settings: none on the card, a write kept nowhere)
            # (GBRUN_CFG=refresh,screen[,dyn]: a file with that REFRESH (0 60 Hz, 1 75, 2 50), DYN LOAD 1 for AT START
            # and SCREEN (1 IPS) for the plugin's own, none for the game's)
            if not (mode & 0x02):
                cf = os.environ.get('GBRUN_CFG')
                if not cf or not path.upper().startswith(b'/NILESWAN/'):
                    uc.reg_write(UC_X86_REG_AX, 4); retf(); return      # FR_NO_FILE
                cf = [int(x) for x in cf.split(',')]
                # (SCREEN is pad[2] in gbswan's file, pad[3] in gbcswan's)
                cur_file[0] = bytearray(b'GC\x01' + bytes([0, 8, 0, cf[2] if len(cf) > 2 else 0, 0, 0, 0, 0, 0 if GBC else cf[1], cf[1] if GBC else 0, cf[0], 0, 1])); cur_file[1] = None
            else:
                cur_file[0] = bytearray(); cur_file[1] = None
        elif path.lower().endswith(b'gbbezel.bin'):
            # (GBRUN_BEZEL=file: the card's /NILESWAN/GBBEZEL.BIN, tools/gb_bezel.py)
            bzf = os.environ.get('GBRUN_BEZEL')
            if not bzf or not os.path.exists(bzf):
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return      # FR_NO_FILE
            cur_file[0] = bytearray(open(bzf, 'rb').read()); cur_file[1] = None
            print('SD: %s opened, %d bytes' % (path.decode('latin1'), len(cur_file[0])))
        elif path.lower().endswith(b'.st0'):
            stf = os.environ.get('GBRUN_STFILE')
            if mode & 0x02:
                cur_file[0] = bytearray(); cur_file[1] = stf
            elif stf and os.path.exists(stf):
                cur_file[0] = bytearray(open(stf, 'rb').read()); cur_file[1] = None
            else:
                uc.reg_write(UC_X86_REG_AX, 4); retf(); return      # FR_NO_FILE
            print('SD: %s opened, mode %02X' % (path.decode('latin1'), mode))
        else:
            cur_file[0] = rom; cur_file[1] = None
        uc.mem_write(ax + 0xA, len(cur_file[0]).to_bytes(4, 'little')); rom_pos[0] = 0
    elif name == 'f_read':
        buf = uc.reg_read(UC_X86_REG_DX)
        sp = uc.reg_read(UC_X86_REG_SP)
        n = int.from_bytes(uc.mem_read(sp + 4, 2), 'little')
        brp = int.from_bytes(uc.mem_read(sp + 6, 2), 'little')
        d = bytes(cur_file[0][rom_pos[0]:rom_pos[0] + n]); rom_pos[0] += len(d)
        uc.mem_write(buf, d); uc.mem_write(brp, len(d).to_bytes(2, 'little'))
        uc.reg_write(UC_X86_REG_AX, 0); retf(4); return
    elif name == 'f_write':
        buf = uc.reg_read(UC_X86_REG_DX)
        sp = uc.reg_read(UC_X86_REG_SP)
        n = int.from_bytes(uc.mem_read(sp + 4, 2), 'little')
        bwp = int.from_bytes(uc.mem_read(sp + 6, 2), 'little')
        p0 = rom_pos[0]
        cur_file[0][p0:p0 + n] = bytes(uc.mem_read(buf, n)); rom_pos[0] = p0 + n
        uc.mem_write(bwp, n.to_bytes(2, 'little'))
        uc.reg_write(UC_X86_REG_AX, 0); retf(4); return
    elif name == 'f_lseek':
        rom_pos[0] = uc.reg_read(UC_X86_REG_DX) | (uc.reg_read(UC_X86_REG_CX) << 16)
    elif name == 'f_truncate':
        del cur_file[0][rom_pos[0]:]
    elif name == 'f_stat':
        uc.reg_write(UC_X86_REG_AX, 4); retf(); return      # FR_NO_FILE
    elif name == 'f_close':
        if cur_file[1] == '-':
            print('profile file:'); print(bytes(cur_file[0]).decode('latin1'))
        elif cur_file[1]:
            open(cur_file[1], 'wb').write(bytes(cur_file[0])); print('SD: %d bytes written to %s' % (len(cur_file[0]), cur_file[1]))
            # GBRUN_PSDUMP=file: with a state's file, the PSRAM banks 0-7Fh as the state left them (tools/gb2wsc.py)
            if os.environ.get('GBRUN_PSDUMP') and cur_file[1] == os.environ.get('GBRUN_STFILE'):
                open(os.environ['GBRUN_PSDUMP'], 'wb').write(b''.join(bytes(psram[i].raw) for i in range(0, 0x80)))
                if os.environ.get('GBRUN_STREQ') == '0':
                    # (tools/gb2wsc.py has what it wants: the builder's run goes no further)
                    # (blocks written in its two passes; added by aot_want, left out, put elsewhere the second time - GB-AOT.md)
                    print('aot builder: %s' % ', '.join('%s %d' % (n_, int.from_bytes(uc.mem_read(syms[n_] & 0xFFFF, 2), 'little')) for n_ in ('drc_blocks', 'drc_aot_added', 'drc_aot_drop', 'drc_aot_moved') if n_ in syms))
                    sys.stdout.flush(); os._exit(0)
        cur_file[1] = None
    elif name == 'fail':
        dx, cx = uc.reg_read(UC_X86_REG_DX), uc.reg_read(UC_X86_REG_CX)
        st['fail'] = '%s %04X' % (bytes(uc.mem_read((dx << 4) + ax, 24)).split(b'\0')[0].decode('latin1'), cx)
        uc.emu_stop(); return
    elif name == 'gbv_frame':
        # (stopped here for an interrupt and started again, this hook is
        # called twice for the one call: count it once, until the
        # function's second instruction has been reached)
        if not st.get('gbv_armed', True): return
        st['gbv_armed'] = False
        st['gbframes'] += 1
        # (GBRUN_FS=n: the menu's FRAMESKIP as n - 1 is AUTO - from the first Game Boy frame on; at the end
        # how many frames had their picture left out, fs_run seen going up)
        if os.environ.get('GBRUN_FS'):
            uc.mem_write(syms['gbv_fs_mode'] & 0xFFFF, bytes([int(os.environ['GBRUN_FS'])]))
            if 'fs_run' in syms:
                v = uc.mem_read(syms['fs_run'] & 0xFFFF, 1)[0]
                if v > st.get('fs_last', 0): st['fs_out'] = st.get('fs_out', 0) + 1
                st['fs_last'] = v; st['fs_longest'] = max(st.get('fs_longest', 0), v)
        # (GBRUN_SRAMBAD=1: the cartridge's RAM - the SRAM's first 32 KiB - loses what is written,
        # FFh again at every Game Boy frame: a console whose SRAM does not keep it)
        if os.environ.get('GBRUN_SRAMBAD'): ctypes.memset(sram[0], 0xFF, 0x8000)
        if GBC and uc.mem_read(syms['gb_dbl'] & 0xFFFF, 1)[0]: st['dblframes'] = st.get('dblframes', 0) + 1
        if GBC and 0xD000 <= int.from_bytes(uc.mem_read((syms['gb'] & 0xFFFF) + 8, 2), 'little') <= 0xE000: st['spdframes'] = st.get('spdframes', 0) + 1
        if os.environ.get('GBRUN_SCROLL'): print('G %d scx %d ws %d line %d' % (st['gbframes'], iram.raw[0x0F43 if GBC else 0x9F43], st['frame'], st['line']))
        if FHASH:
            # GBRUN_FHASH=file: the Game Boy's memory at each of its frames' ends (to find where two runs part)
            m = iram.raw
            g = gbmem(m)
            fields = g[:4]
            if GBC and os.environ.get('GBRUN_FHASH_CGB'):
                fields += gbc_extra(m, g)
            FHASH.write('%d %s\n' % (st['gbframes'], ' '.join('%08X' % zlib.crc32(x) for x in fields)))
        if os.environ.get('GBRUN_DUMPAT') and st['gbframes'] == int(os.environ['GBRUN_DUMPAT'].split(':')[0]):
            # GBRUN_DUMPAT=frame:file: the internal RAM at that Game Boy frame's end
            open(os.environ['GBRUN_DUMPAT'].split(':')[1], 'wb').write(bytes(iram.raw))
            open(os.environ['GBRUN_DUMPAT'].split(':')[1] + '.w', 'wb').write(gbmem(bytes(iram.raw))[1])
            open(os.environ['GBRUN_DUMPAT'].split(':')[1] + '.s0', 'wb').write(sram[0].raw)
            open(os.environ['GBRUN_DUMPAT'].split(':')[1] + '.p42', 'wb').write(psram[0x42 ^ iram.raw[0xFDAE]].raw)
        if GBTIME:
            # (frames, keys and the profile's start by Game Boy frames: the
            # same game whatever the plugin's speed)
            g = st['gbframes']
            if g in KEYS: st['keys'] = KEYS[g]
            # GBRUN_PFREQ=frame: PROFILER SAVE asked for at that Game Boy frame
            if os.environ.get('GBRUN_PFREQ') and g == int(os.environ['GBRUN_PFREQ']):
                uc.mem_write(syms['pf_req'], b'\x01')
            # GBRUN_STREQ=frame: a state kept at that Game Boy frame (as START + A);
            # 0: before the game's first instruction (gb_emulate: tools/gb2wsc.py)
            if os.environ.get('GBRUN_STREQ') and g == int(os.environ['GBRUN_STREQ']) and g:
                uc.mem_write(syms['st_req'], b'\x01')
            # GBRUN_STBACK=frame: the state brought back at that frame (as START + B)
            if os.environ.get('GBRUN_STBACK') and g == int(os.environ['GBRUN_STBACK']):
                uc.mem_write(syms['st_req'], b'\x02')
            if CYCLES and g == PROF_FROM:
                prof.clear(); hot.clear(); (CALLS.clear() if CALLS is not None else None); fhot.clear(); fcnt.clear(); prof_gb0[0] = g
                if LJ is not None: LJ.clear()
                if LAND is not None: LAND.clear()
                if callers is not None: callers.clear()
            if g >= FRAMES: st['stop'] = True; uc.emu_stop()
        return
    uc.reg_write(UC_X86_REG_AX, 0); retf()
for n in ('f_mount', 'f_mkdir', 'f_open', 'f_read', 'f_write', 'f_close', 'f_stat', 'f_lseek', 'f_truncate', 'fail', 'gbv_frame'):
    if n in syms: uc.hook_add(UC_HOOK_CODE, h_sd, n, syms[n], syms[n])
def h_arm(uc, addr, size, _): st['gbv_armed'] = True
if 'gbv_frame' in syms:
    _a = syms['gbv_frame'] + next(_md.disasm(bytes(uc.mem_read(syms['gbv_frame'], 8)), 0)).size
    uc.hook_add(UC_HOOK_CODE, h_arm, None, _a, _a)

# GBRUN_IOHIST=1: the addresses gbd_write and gbd_read - the writes and
# reads that go through C - are called for, by how many times a Game Boy
# frame, from GBRUN_PROF_FROM (which registers a game's time goes on)
if os.environ.get('GBRUN_IOHIST') and 'gbd_write' in syms:
    import atexit as _ae7
    _ioh = {'w': collections.Counter(), 'r': collections.Counter(), 'g0': None}
    def h_ioh(uc, addr, size, k):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        if _ioh['g0'] is None: _ioh['g0'] = st['gbframes']
        _ioh[k][uc.reg_read(UC_X86_REG_AX)] += 1
    uc.hook_add(UC_HOOK_CODE, h_ioh, 'w', syms['gbd_write'], syms['gbd_write'])
    if 'gbd_read' in syms: uc.hook_add(UC_HOOK_CODE, h_ioh, 'r', syms['gbd_read'], syms['gbd_read'])
    def _ioh_out():
        g = max(1, st['gbframes'] - (_ioh['g0'] or 0))
        for k, t in (('w', 'written'), ('r', 'read')):
            print('through C, %s, a Game Boy frame: %s' % (t, ', '.join('%04X %.1f' % (a, n / g) for a, n in _ioh[k].most_common(24)) or 'none'))
    _ae7.register(_ioh_out)

# GBRUN_SPRHASH=file (gbcswan): at each return of gbv_frame, a line with the
# Game Boy frame's number and the CRC of the WS sprite table that frame
# made as it will be seen - each sprite's place, its attributes and its
# tile's planes 0 and 1 (of a copy to be made at the vertical blank: its
# tile's). Not the tiles' numbers: the places the copies get depend on how
# fast the plugin runs. For comparing two builds, frame by frame.
if os.environ.get('GBRUN_SPRHASH') and GBC and 'gbv_frame' in syms:
    SPRHASH = open(os.environ['GBRUN_SPRHASH'], 'w')
    def h_sprhash(uc, addr, size, _):
        m = iram.raw
        b = lambda n: m[syms[n] & 0xFFFF]
        w = lambda a: m[a] | m[a + 1] << 8
        tab, n = (w(syms['gbv_spr_back'] & 0xFFFF), b('spr_made_n')) if b('spr_made') else (w(syms['spr_front'] & 0xFFFF), b('spr_front_n'))
        late = set(m[0x3FA0:0x3FA0 + b('spr_late_n')])      # (GB_SPR_LATE)
        own = syms.get('gbv_spr_owner', syms.get('spr_owner')) & 0xFFFF
        out = []
        for i in range(n):
            s0 = w(tab + 4 * i); t = s0 & 0x1FF
            if 434 <= t < 512 and t - 434 in late:
                t = w(own + 2 * (t - 434))
                t = 512 + (t & 0xFF) if t & 0x100 else t
            out.append(bytes((s0 >> 8 & 0xFE, m[tab + 4 * i + 2], m[tab + 4 * i + 3])) + b''.join(m[0x4000 + 32 * t + 4 * r:0x4000 + 32 * t + 4 * r + 2] for r in range(8)))
        SPRHASH.write('%d %d %08X\n' % (st['gbframes'], n, zlib.crc32(b''.join(out))))
    _t = syms['gbv_frame']
    for _s in f.iter_sections():
        if _s['sh_flags'] & 4 and _s['sh_size'] and _s['sh_type'] == 'SHT_PROGBITS':
            _d = _s.data(); _i = _d.find(b'\x9A')
            while _i >= 0 and _i + 5 <= len(_d):
                if ((int.from_bytes(_d[_i + 3:_i + 5], 'little') << 4) + int.from_bytes(_d[_i + 1:_i + 3], 'little')) & 0xFFFFF == _t:
                    _r = ((_s['sh_addr'] & 0xFFFFF) + _i + 5) & 0xFFFFF
                    uc.hook_add(UC_HOOK_CODE, h_sprhash, None, _r, _r)
                _i = _d.find(b'\x9A', _i + 1)

# GBRUN_TRUTH=1: each picture in GBRUN_SHOTS against the same picture with
# the patterns as the Game Boy had them at line 0 of the frame shown
# (the tiles, and what gb_video.c keeps to copy to them later): T lines,
# pixels unlike with all the patterns put back and with the sprites' only.
# GBRUN_NOTQ=1: gb_video.c never keeps the patterns late
truth = {'fifo': [], 'cur': None, 'line0': None, 'shown': None}
def _w(n): return iram.raw[syms[n] & 0xFFFF] | iram.raw[(syms[n] & 0xFFFF) + 1] << 8
def _b(n): return iram.raw[syms[n] & 0xFFFF] if not isinstance(iram.raw[syms[n] & 0xFFFF], bytes) else iram.raw[syms[n] & 0xFFFF][0]
def h_line0(uc, addr, size, _):
    m = bytearray(bytes(iram.raw[0x2000:0x3800]))
    if 'gbv_tq_cur' in syms:
        cur, pend, n = _b('gbv_tq_cur'), _b('tq_pend'), _b('gbv_tq_n')
        c = syms['tq_cnt'] & 0xFFFF
        cnt = bytes(iram.raw[c:c + 3])
        for g, k in [((cur + 3 - j) % 3, cnt[(cur + 3 - j) % 3]) for j in range(pend, 0, -1)] + [(cur, n)]:
            for i in range(k):
                a = int.from_bytes(bytes(iram.raw[0xCDB0 + (g * 32 + i) * 2:0xCDB2 + (g * 32 + i) * 2]), 'little') - 0x2000
                m[a:a + 16] = bytes(iram.raw[0xF800 + g * 512 + i * 16:0xF810 + g * 512 + i * 16])
    truth['line0'] = bytes(m)
def h_truth_frame(uc, addr, size, _):
    if os.environ.get('GBRUN_NOTQ'): uc.mem_write(syms['gbv_pw_last'] & 0xFFFF, b'\0\0')
    if truth.get('last') == st['gbframes']: return
    truth['last'] = st['gbframes']
    truth['fifo'].append((st['gbframes'], truth['line0']))
    if os.environ.get('GBRUN_TRUTHQ'):
        pw = int.from_bytes(bytes(iram.raw[syms['gbv_pw_last'] & 0xFFFF:(syms['gbv_pw_last'] & 0xFFFF) + 2]), 'little')
        sp = bytes(iram.raw[0x5800:0x5A00])
        tl = sorted(set((sp[i] | sp[i + 1] << 8) & 0x1FF for i in range(0, 160, 4) if sp[i + 2] < 144))
        print('Q ws %d line %d gb %d pw %04X tile %d on %d left %d spr %s' % (st['frame'], st['line'], st['gbframes'], pw, (pw - 0x8000) >> 4 if pw else -1, _b('gbv_tq_on'), _b('tq_left'), tl))
if os.environ.get('GBRUN_EMITLOG'):
    _ef = int(os.environ['GBRUN_EMITLOG'])
    def h_emit(uc, addr, size, _):
        if st['gbframes'] >= _ef and st['gbframes'] < _ef + 2:
            dx = uc.reg_read(UC_X86_REG_DX)
            print('WIN ram %X ce %X LB %X lo %X' % (bank['ram'], ports[0xCE], LB(0xD), _w('list_made')))
            print('EMIT %d line %d what %d s %s' % (st['gbframes'], uc.reg_read(UC_X86_REG_AX) & 0xFF, uc.reg_read(UC_X86_REG_CX) & 0xFF, bytes(iram.raw[dx:dx + 7]).hex()))
    def h_ml(uc, addr, size, _):
        if st['gbframes'] >= _ef and st['gbframes'] < _ef + 2:
            n = _b('gbv_raw_n')
            for o_ in (0, 0x1400): print('MEM %X %s' % (o_, ' | '.join(bytes(psram[LB(0xD)].raw[o_ + i:o_ + i + 8]).hex() for i in range(0, 64, 16))))
            print('MKLIST %d n %d %s' % (st['gbframes'], n, ' | '.join(bytes(iram.raw[0xF800 + i * 8:0xF807 + i * 8]).hex() for i in range(n))))
    uc.hook_add(UC_HOOK_CODE, h_emit, None, syms['emit'], syms['emit'])
    uc.hook_add(UC_HOOK_CODE, h_ml, None, syms['make_list'], syms['make_list'])
if os.environ.get('GBRUN_TRLOG'):
    _trf = int(os.environ['GBRUN_TRLOG']); trc = collections.Counter(); trn = [0]
    def h_tr_blk(uc, addr, size, _):
        if st['gbframes'] >= _trf:
            g = syms['gb'] & 0xFFFF
            pc = iram.raw[g + 10] | iram.raw[g + 11] << 8; bk = iram.raw[g + 16] | iram.raw[g + 17] << 8
            trc[(pc, bk if 0x4000 <= pc < 0x8000 else 0)] += 1; trn[0] += 1
    def h_flush_(uc, addr, size, _):
        if st['gbframes'] >= _trf: trc[('flush', 0)] += 1
        # (and why, as far as the plugin's own notes say: the return address too)
        sp = uc.reg_read(UC_X86_REG_SP); ss = uc.reg_read(UC_X86_REG_SS)
        ret = int.from_bytes(uc.mem_read(ss * 16 + sp, 2), 'little')
        print('FLUSH %d from %04X %s' % (st['gbframes'], ret, ' '.join('%s=%d' % (n_, iram.raw[syms[n_] & 0xFFFF]) for n_ in ('drc_cart_breaks', 'drc_cartp', 'drc_cart_unsure', 'gbc_wmap', 'gb_dbl', 'drc_spd_fixed', 'drc_flushes') if n_ in syms)))
    uc.hook_add(UC_HOOK_CODE, h_tr_blk, None, syms['translate_block'], syms['translate_block'])
    if 'flush' in syms: uc.hook_add(UC_HOOK_CODE, h_flush_, None, syms['flush'], syms['flush'])
    import atexit
    atexit.register(lambda: print('TRLOG total %d distinct %d top %s' % (trn[0], len(trc), ' '.join('%s/%s:%d' % (('%04X' % k[0]) if isinstance(k[0], int) else k[0], k[1], v) for k, v in trc.most_common(30)))))
if os.environ.get('GBRUN_TRUTH') and 'gbv_line0' in syms:
    uc.hook_add(UC_HOOK_CODE, h_line0, None, syms['gbv_line0'], syms['gbv_line0'])
    uc.hook_add(UC_HOOK_CODE, h_truth_frame, None, syms['gbv_frame'], syms['gbv_frame'])

cyc = [0, 0]      # V30MZ cycles run; where the line being run ends
prof = {}
if CYCLES:
    # Mednafen's V30MZ costs: wsrun.py's table (taken from its source)
    import bisect, collections
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wsrun.py')).read()
    exec(src[src.index('STR_CYC = '):src.index('def cost(code):')], globals())
    funcs = []
    for y in f.get_section_by_name('.symtab').iter_symbols():
        if y['st_info']['type'] == 'STT_FUNC' and y['st_size']:
            a0 = y['st_value'] & 0xFFFFF
            funcs.append((a0, a0 + y['st_size'], y.name))
    funcs.sort(); starts = [x[0] for x in funcs]
    stubs_n = syms['drc_stubs_end'] - syms['drc_stubs'] if 'drc_stubs' in syms else 0
    # (the routines copied to each bank of code: by their labels in gb_drc_asm.s)
    sl = sorted((v - syms['drc_stubs'], k) for k, v in syms.items() if k.startswith('s_') and syms['drc_stubs'] <= v < syms['drc_stubs_end']) if 'drc_stubs' in syms else []
    stub_at = [0] + [x[0] for x in sl]; stub_names = ['table'] + [x[1] for x in sl]
    labs = sorted((v, k) for k, v in syms.items() if v >= 0xF0000 and not k.endswith(('!', '&')) and not k.startswith(('.', '$')))
    lab_at = [x[0] for x in labs]; lab_names = [x[1] for x in labs]
    def where(addr):
        if 0x50000 <= addr < 0xD0000:
            if (addr & 0xFFFF) >= stubs_n: return 'translated code'
            i = bisect.bisect_right(stub_at, addr & 0xFFFF) - 1
            # (and the label inside it, when it is not the routine's own:
            # the copy loops' copy_k, copy_movs and copy_do come after
            # s_skip_mode's label and before the next s_ one, and were
            # counted as s_skip_mode - Toki Tori's 17% and Crystalis's
            # 11% "in s_skip_mode" were their copies, patch 579)
            j = bisect.bisect_right(alab_at, addr & 0xFFFF) - 1
            if j >= 0 and alab_names[j] != stub_names[i]: return 'routine ' + stub_names[i] + '/' + alab_names[j]
            return 'routine ' + stub_names[i]
        i = bisect.bisect_right(starts, addr) - 1
        if i >= 0 and funcs[i][0] <= addr < funcs[i][1]: return funcs[i][2]
        # (assembly: labels with no size; the nearest one before)
        j = bisect.bisect_right(lab_at, addr) - 1
        return lab_names[j] if j >= 0 and addr - lab_at[j] < 0x200 else '?%05X' % (addr & 0xFFF00)
    prof = collections.Counter()
    wrthist = collections.Counter()
    if os.environ.get('GBRUN_WRTHIST'):
        import atexit
        atexit.register(lambda: print('WRTHIST', ' '.join('%04X:%d' % kv for kv in wrthist.most_common(24))))
    LJ = {} if os.environ.get('GBRUN_LONGJ') else None; lj_prev = [None, None]
    LAND = collections.Counter() if os.environ.get('GBRUN_LAND') else None
    if LAND is not None:
        import atexit
        def _land():
            fr = max(1, st['gbframes'] - int(os.environ.get('GBRUN_PROF_FROM', '0')))
            with open(os.environ['GBRUN_LAND'], 'w') as f:
                f.write('frames %d\n' % fr)
                for (k, a), v in sorted(LAND.items()): f.write('%s %X %d\n' % (k, a, v))
        atexit.register(_land)
    # (every label of the routines, not only s_: gbrelax.py's names)
    _al = sorted((v - syms['drc_stubs'], k) for k, v in syms.items() if 'drc_stubs' in syms and syms['drc_stubs'] <= v < syms['drc_stubs_end'] and not k.endswith(('!', '&')) and not k.startswith(('.', '$')))
    alab_at = [x[0] for x in _al]; alab_names = [x[1] for x in _al]
    if LJ is not None:
        import atexit
        def _lj():
            fr = max(1, st['gbframes'] - int(os.environ.get('GBRUN_PROF_FROM', '0')))
            tot = sum(v[1] for v in LJ.values())
            print('long conditional jumps: %d places come to; their short jumps taken %.1f times a frame (4 cycles each: %.0f a frame)' % (len(LJ), tot / fr, 4 * tot / fr))
            for k, v in sorted(LJ.items(), key=lambda kv: -kv[1][1])[:40]:
                print('   %-28s come to %8.1f a frame, going on %8.1f' % (k, v[0] / fr, v[1] / fr))
        atexit.register(_lj)
    HOT = bool(os.environ.get('GBRUN_HOT'))     # GBRUN_HOT=1: the blocks most cycles are spent in
    hot = collections.Counter(); hcnt = collections.Counter()
    FUNC = os.environ.get('GBRUN_FUNC')     # GBRUN_FUNC=name: that function's instructions by cycles
    FUNC_P = FUNC_S = None
    if FUNC in stub_names:
        # (or a routine of gb_drc_asm.s, by its label: all of it, the labels inside too)
        FUNC = 'routine ' + FUNC; FUNC_P = FUNC + '/'
    elif FUNC in alab_names:
        FUNC_S = '/' + FUNC     # (or the part of a routine after a label inside it)
    # GBRUN_CALLS=1: every function of the plugin by its cycles (its own, not its callees') and the times it is entered, from GBRUN_PROF_FROM
    CALLS = collections.Counter() if os.environ.get('GBRUN_CALLS') else None
    fstart = set(starts)
    fhot = collections.Counter(); fcnt = collections.Counter()
    jst = [0, 0, 0, 0]
    prev_a = [0]      # (the instruction before the one being counted)
    KIND = collections.Counter() if os.environ.get('GBRUN_KIND') and HW else None
    K_N = b'\xC6\x06' + (syms.get('drc_n', 0) & 0xFFFF).to_bytes(2, 'little'); K_CYC = b'\x83\x2E' + (syms.get('gbf_cyc', 0) & 0xFFFF).to_bytes(2, 'little'); K_CYC2 = b'\x83\x3E' + K_CYC[2:]
    ccache = {}
    def h_cyc(uc, addr, size, _):
        # (Unicorn drops what a hook raises: say it)
        try: h_cyc2(uc, addr, size)
        except Exception:
            import traceback; traceback.print_exc()
            print('at %05X size %d cs %04X ip %04X' % (addr, size, uc.reg_read(UC_X86_REG_CS), uc.reg_read(UC_X86_REG_IP)))
            os._exit(1)
    _wrt_off = (syms['s_wrt'] - syms['drc_stubs']) if os.environ.get('GBRUN_WRTHIST') and 'drc_stubs' in syms else -1
    _TREG = {'AX': UC_X86_REG_AX, 'BX': UC_X86_REG_BX, 'CX': UC_X86_REG_CX, 'DX': UC_X86_REG_DX,
             'SI': UC_X86_REG_SI, 'DI': UC_X86_REG_DI, 'BP': UC_X86_REG_BP, 'SP': UC_X86_REG_SP}
    _treg = lambda r: uc.reg_read(_TREG[r])     # (a register for the model: the words at odd addresses)
    def h_cyc2(uc, addr, size):
        if _wrt_off >= 0 and 0x50000 <= addr < 0xD0000 and (addr & 0xFFFF) == _wrt_off and st.get('prof_on', True):
            _si = uc.reg_read(UC_X86_REG_SI); wrthist[_si if (_si >> 8) in (0xFF, 0x00, 0x40, 0x20, 0x21) else (_si >> 8) << 8] += 1
        code = bytes(uc.mem_read(addr, size))
        k = ccache.get(code)
        if k is None or code[0] in (0xF2, 0xF3):
            k = cost_hw(code, uc.reg_read(UC_X86_REG_CX), jst[2] != addr) if HW else cost_m(code, uc.reg_read(UC_X86_REG_CX), jst[2] != addr) + (0,)
            if code[0] not in (0xF2, 0xF3): ccache[code] = k
        c, ex, fl = k
        if TIMER is not None:
            # (the cycles: the model's, a cycle at a time; cost_hw's ex and fl only say what kind the instruction is)
            c = TIMER.cost_m(code, uc.reg_read(UC_X86_REG_CX), jst[2] != addr, addr=addr, cs=uc.reg_read(UC_X86_REG_CS),
                             ds=uc.reg_read(UC_X86_REG_DS), es=uc.reg_read(UC_X86_REG_ES), ss=uc.reg_read(UC_X86_REG_SS),
                             regs=_treg)[0]
        if addr != jst[1]:
            if LAND is not None and (jst[0] or jst[3]):
                # GBRUN_LAND=file: every place a jump, a call or a return lands on outside the translated code, with how often
                # (R offset: in the routines copied to each bank of code; F address: the plugin's own code)
                if 0x50000 <= addr < 0xD0000:
                    if (addr & 0xFFFF) < stubs_n: LAND['R', addr & 0xFFFF] += 1
                    else: LAND['T', addr & 1] += 1
                else: LAND['F', addr] += 1
            if TIMER is None:
                if jst[0]: c += jst[0]
                if HW and (jst[0] or jst[3]) and addr & 1: c += 1
        if KIND is not None:
            # GBRUN_KIND=1 (with GBRUN_HW): the cycles of the translated code and of its routines by what they are spent on
            w = where(addr)
            if w[0] == 't' or w[:7] == 'routine':
                g = 'T ' if w[0] == 't' else 'R '
                KIND[g + 'all'] += c
                if addr != jst[1]:
                    if jst[0]: KIND[g + 'jump taken (3 each)'] += jst[0]
                    if (jst[0] or jst[3]) and addr & 1: KIND[g + 'odd target (1 each)'] += 1
                h = HWP.get(code)
                if h: KIND[g + 'longer to fetch than to run'] += h[0]; KIND[g + 'accesses to memory'] += h[1]
                o = code[0]
                if code[:4] == K_N: KIND[g + 'the N flag stored (mov byte [drc_n], n)'] += k[0]
                elif code[:4] == K_CYC or code[:4] == K_CYC2 or code[:2] in (b'\x83\xEF', b'\x85\xFF'): KIND[g + 'the cycles counted (sub word [gbf_cyc], n; sub di, n)'] += k[0]
                elif code[:2] in (b'\x89\x3E', b'\x8B\x3E') and code[2:4] == K_CYC[2:]: KIND[g + 'the cycles to and from DI around a routine'] += k[0]
                elif o == 0xE9 and -128 <= int.from_bytes(code[1:3], 'little', signed=True) + 3 - 2 + 2 < 126: KIND[g + 'jmp near to a place a short jump reaches'] += k[0]
                if o in (0xE8, 0xC3, 0xC2): KIND[g + 'call, ret'] += k[0]
                elif o in (0xE9, 0xEB): KIND[g + 'jmp'] += k[0]
                elif 0xE4 <= o < 0xE8 or 0xEC <= o < 0xF0: KIND[g + 'ports'] += k[0]
                elif 0x50 <= o < 0x60 or o in (0x9C, 0x9D): KIND[g + 'push, pop'] += k[0]
                elif o in (0x26, 0x2E, 0x36, 0x3E): KIND[g + 'with a segment prefix'] += k[0]
        prev_a[0] = jst[2]
        jst[0] = ex; jst[1] = addr + size; jst[2] = addr; jst[3] = fl
        cyc[0] += c
        w = where(addr)
        prof[w] += c
        if LJ is not None:
            # GBRUN_LONGJ=1: the conditional jumps the assembler made long (jcc +3; jmp near): how often each is come to, and how
            # often its short jump is taken (the way that goes on, 4 cycles more than a short jump not taken would be)
            if lj_prev[0] is not None:
                if addr == lj_prev[0] + 5: LJ[lj_prev[1]][1] += 1
                lj_prev[0] = None
            if 0x70 <= code[0] <= 0x7F and len(code) == 2 and code[1] == 3 and w != 'translated code' and uc.mem_read(addr + 2, 1)[0] == 0xE9:
                if w[:7] == 'routine':
                    o = addr & 0xFFFF; i = bisect.bisect_right(stub_at, o) - 1; key = '%s+%X' % (stub_names[i], o - stub_at[i])
                    j = bisect.bisect_right(alab_at, o) - 1
                    if j >= 0: key = '%s+%X' % (alab_names[j], o - alab_at[j])
                else:
                    j = bisect.bisect_right(lab_at, addr) - 1; key = '%s+%X' % (lab_names[j], addr - lab_at[j]) if j >= 0 else '%05X' % addr
                LJ.setdefault(key, [0, 0])[0] += 1
                lj_prev[0] = addr; lj_prev[1] = key
        if w == 'translated code' and HOT: hot[addr] += c; hcnt[addr] += 1
        if FUNC is not None and (w == FUNC or (FUNC_P is not None and w.startswith(FUNC_P))
                                 or (FUNC_S is not None and w.endswith(FUNC_S))):
            fhot[addr] += c; fcnt[addr] += 1
        if CALLS is not None and addr in fstart: CALLS[w] += 1
        if cyc[0] >= cyc[1]: uc.emu_stop()
    if not HW_FROM: uc.hook_add(UC_HOOK_CODE, h_cyc)

def irq(n):
    """the interrupt, if they are enabled; True if taken"""
    fl = uc.reg_read(UC_X86_REG_EFLAGS)
    if not fl & 0x200: return False
    vec = ((ports[0xB0] & 0xF8) + n) * 4
    ip, cs = int.from_bytes(uc.mem_read(vec, 2), 'little'), int.from_bytes(uc.mem_read(vec + 2, 2), 'little')
    sp = (uc.reg_read(UC_X86_REG_SP) - 6) & 0xFFFF
    ss = uc.reg_read(UC_X86_REG_SS) << 4
    uc.mem_write(ss + sp, uc.reg_read(UC_X86_REG_IP).to_bytes(2, 'little') + uc.reg_read(UC_X86_REG_CS).to_bytes(2, 'little') + (fl & 0xFFFF).to_bytes(2, 'little'))
    uc.reg_write(UC_X86_REG_SP, sp)
    uc.reg_write(UC_X86_REG_EFLAGS, fl & ~0x300)
    uc.reg_write(UC_X86_REG_CS, cs); uc.reg_write(UC_X86_REG_IP, ip)
    st['halted'] = False
    return True

def pal_of(mem):
    return [int.from_bytes(mem[0xFE00 + i * 2:0xFE02 + i * 2], 'little') for i in range(256)]
def render_line(mem, p, y, pal):
    """224 pixels of line y from the internal RAM and the ports: the color
    mode with 2 bits a pixel (60h = 80h)"""
    b4 = (p[0x60] & 0xE0) == 0xC0
    def tile_px(t, r, c):
        b = 7 - c
        if b4:
            # (the 4 bits a pixel mode, planar: 32 bytes a tile from 4000h)
            a = 0x4000 + t * 32 + r * 4
            return (mem[a] >> b & 1) | (mem[a + 1] >> b & 1) << 1 | (mem[a + 2] >> b & 1) << 2 | (mem[a + 3] >> b & 1) << 3
        a = 0x2000 + t * 16 + r * 2
        return (mem[a] >> b & 1) | (mem[a + 1] >> b & 1) << 1
    def screen(scr, x):
        base = ((p[7] >> 4) if scr else (p[7] & 15)) << 11
        sx = (x + p[0x12 if scr else 0x10]) & 255
        sy = (y + p[0x13 if scr else 0x11]) & 255
        a = base + ((sy >> 3) * 32 + (sx >> 3)) * 2
        e = mem[a] | mem[a + 1] << 8
        t = (e & 0x1FF) | ((e >> 13) & 1) << 9
        r, c = sy & 7, sx & 7
        if e & 0x8000: r = 7 - r
        if e & 0x4000: c = 7 - c
        px = tile_px(t, r, c)
        pl = (e >> 9) & 15
        # color 0: seen in palettes 0-3 and 8-11, clear in the others
        # (in the 4 bpp mode clear in all)
        return pal[pl * 16 + px] if px or not (pl & 4 or b4) else None
    ctrl = p[0]
    tab = (p[4] & 0x3F) << 9
    spr = []
    if ctrl & 4:
        for i in range(p[5], min(p[5] + p[6], 128)):
            s = mem[tab + i * 4:tab + i * 4 + 4]
            if (y - s[2]) & 255 < 8: spr.append(s)
        spr = spr[:32]
    out = bytearray()
    for x in range(224):
        c = pal[p[1]]
        if ctrl & 1:
            v = screen(0, x)
            if v is not None: c = v
        lo = hi = None
        for s in reversed(spr):         # (lower index on top)
            dx = (x - s[3]) & 255
            if dx >= 8: continue
            if ctrl & 8:
                ins = p[0xC] <= x <= p[0xE] and p[0xD] <= y <= p[0xF]
                if ins == bool(s[1] & 0x10): continue
            dy = (y - s[2]) & 255
            if s[1] & 0x80: dy = 7 - dy
            if s[1] & 0x40: dx = 7 - dx
            px = tile_px(s[0] | (s[1] & 1) << 8, dy, dx)
            pl = 8 + ((s[1] >> 1) & 7)
            if not px and (pl & 4 or b4): continue
            cc = pal[pl * 16 + px]
            if s[1] & 0x20: hi, lo = cc, None
            else: lo, hi = cc, None
        if lo is not None: c = lo
        if ctrl & 2:
            inside = p[8] <= x <= p[0xA] and p[9] <= y <= p[0xB]
            if not (ctrl & 0x20) or (inside != bool(ctrl & 0x10)):
                v = screen(1, x)
                if v is not None: c = v
        if hi is not None: c = hi
        out += bytes((((c >> 8) & 15) * 17, ((c >> 4) & 15) * 17, (c & 15) * 17))
    return bytes(out)

if os.environ.get('GBRUN_WATCH'):
    # GBRUN_WATCH=addr: every write to that byte of the internal RAM, with the
    # Game Boy's PC as the plugin has it (gb.pc: the last block's exit) and A
    was = [int(x, 16) for x in os.environ['GBRUN_WATCH'].split(',')]
    def h_w(uc, access, addr, size, value, _):
        g = syms['gb']
        m = uc.mem_read(g, 12)
        if st['gbframes'] < int(os.environ.get('GBRUN_WATCH_FROM', '0')): return
        ev = int.from_bytes(uc.mem_read(syms['gbf_ev_pos'] & 0xFFFF, 2), 'little'); cy = int.from_bytes(uc.mem_read(syms['gbf_cyc'] & 0xFFFF, 2), 'little', signed=True)
        print('W %04X=%02X pc=%04X gbframe=%d a=%02X pos=%d line=%d cyc=%d' % (addr, value & 0xFF, m[10] | m[11] << 8, st['gbframes'], uc.reg_read(UC_X86_REG_AX) & 0xFF, (ev - cy) % 17556, ((ev - cy) % 17556) // 114, cy))
    for wa in was: uc.hook_add(UC_HOOK_MEM_WRITE, h_w, None, wa, wa)
vlines = None
if os.environ.get('GBRUN_VRAMLINES'):
    # GBRUN_VRAMLINES=frame: from that Game Boy frame on, the writes to the
    # patterns (8000h-97FFh) by the Game Boy line they are made at: which
    # tiles a program rewrites while the picture is being drawn
    import collections as _c2
    vlines = _c2.defaultdict(_c2.Counter)
    vtf = _c2.defaultdict(set)     # the tiles written in each Game Boy frame (144 to 144)
    def h_vw(uc, access, addr, size, value, _):
        if st['gbframes'] < int(os.environ['GBRUN_VRAMLINES']): return
        ev = int.from_bytes(uc.mem_read(syms['gbf_ev_pos'] & 0xFFFF, 2), 'little'); cy = int.from_bytes(uc.mem_read(syms['gbf_cyc'] & 0xFFFF, 2), 'little', signed=True)
        vlines[(addr - 0x2000) >> 4][((ev - cy) % 17556) // 114] += 1
        vtf[st['gbframes']].add((addr - 0x2000) >> 4)
    uc.hook_add(UC_HOOK_MEM_WRITE, h_vw, None, 0x2000, 0x37FF)
opmix = None
if os.environ.get('GBRUN_OPMIX') and 'translate_block' in syms:
    # GBRUN_OPMIX=1: the Game Boy instructions translated since GBRUN_PROF_FROM, by opcode
    import collections as _c3
    opmix = _c3.Counter()
    def h_opmix(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        r = lambda n, k: bytes(iram.raw[(syms[n] & 0xFFFF):(syms[n] & 0xFFFF) + k])
        n = r('n_ins', 1)[0]; tb = int.from_bytes(r('tbase', 2), 'little'); tl = r('tlen', 1)[0]; buf = r('tbuf', 128)
        pcs = r('i_pc', 2 * n)
        for i in range(n):
            o = (int.from_bytes(pcs[2 * i:2 * i + 2], 'little') - tb) & 0xFFFF
            if o < tl: opmix[buf[o] if buf[o] != 0xCB or o + 1 >= tl else 0x100 | buf[o + 1]] += 1
            else: opmix[-1] += 1
    uc.hook_add(UC_HOOK_CODE, h_opmix, None, syms['translate_block'], syms['translate_block'])
if 'gbv_note' in syms:
    # a state kept or brought back (gb_main.c): the Game Boy's memory then
    def h_note(uc, addr, size, _):
        g = gbmem(bytes(iram.raw))
        print('NOTE gb %d: video %08X work %08X sprites %08X high %08X io %08X' % (st['gbframes'], zlib.crc32(g[0]), zlib.crc32(g[1]), zlib.crc32(g[2]), zlib.crc32(g[3]), zlib.crc32(g[4])))
    uc.hook_add(UC_HOOK_CODE, h_note, None, syms['gbv_note'], syms['gbv_note'])
# GBRUN_TRAIL=1: the last 48 instructions' addresses, printed if the run stops
TRAIL = None
# GBRUN_PATLOG=1: copy_do's copies into the patterns (gb_drc_asm.s): frame, bytes, the cycles left
if os.environ.get('GBRUN_PATLOG') and 'copy_pat' in syms:
    def h_pat(uc, access, addr, size, value, _):
        if value == 1:
            print('PAT gb %d: %d bytes to %04X, cyc %d' % (st['gbframes'], uc.reg_read(UC_X86_REG_CX), uc.reg_read(UC_X86_REG_DI), int.from_bytes(uc.mem_read(syms['gbf_cyc'] & 0xFFFF, 2), 'little', signed=True)))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_pat, None, syms['copy_pat'] & 0xFFFF, syms['copy_pat'] & 0xFFFF)
# GBRUN_UNRLOG=1: the s_unr_de / s_unr_bc calls (stub table entries 42, 43: 5000:007E, 5000:0081): HL, DE or BC, n
UNRLOG = collections.Counter() if os.environ.get('GBRUN_UNRLOG') else None
if UNRLOG is not None:
    def h_unr(uc, addr, size, _):
        sp = uc.reg_read(UC_X86_REG_SP); ss = uc.reg_read(UC_X86_REG_SS); cs = uc.reg_read(UC_X86_REG_CS)
        ret = int.from_bytes(uc.mem_read((ss << 4) + sp, 2), 'little')
        n = int.from_bytes(uc.mem_read((cs << 4) + ret, 2), 'little')
        de = _ == 0x7E
        r = uc.reg_read(UC_X86_REG_DX if de else UC_X86_REG_CX)
        UNRLOG[('de' if de else 'bc', uc.reg_read(UC_X86_REG_BX) >> 8, r >> 8, (r & 0xFF) + n > 256, n)] += 1
    _unr_set = [False]
    def unr_arm():
        # (the jump table's entries 42 and 43 to their stubs, in every code segment)
        for _sg in range(0x50000, 0xD0000, 0x10000):
            for e in (0x7E, 0x81):
                b = uc.mem_read(_sg + e, 3)
                if b[0] != 0xE9: continue
                t = _sg + ((e + 3 + int.from_bytes(b[1:], 'little')) & 0xFFFF)
                uc.hook_add(UC_HOOK_CODE, h_unr, e, t, t)
        _unr_set[0] = True
        print('UNRARM', [hex(x) for x in uc.mem_read(0x5007E, 6)])
if os.environ.get('GBRUN_TRAIL'):
    import collections as _ct
    TRAIL = _ct.deque(maxlen=int(os.environ["GBRUN_TRAIL"]))
    uc.hook_add(UC_HOOK_CODE, lambda uc, addr, size, _: TRAIL.append(addr))
# GBRUN_SPCHECK=1: the stack at gbd_leave as gbd_enter left it? (with GBRUN_TRAIL: where it went wrong)
if os.environ.get('GBRUN_SPCHECK') and 'gbd_enter' in syms:
    _spc = {}
    def h_enter(uc, addr, size, _): _spc['sp'] = uc.reg_read(UC_X86_REG_SP)
    def h_leave(uc, addr, size, _):
        sp = uc.reg_read(UC_X86_REG_SP)
        if 'sp' in _spc and sp != _spc['sp'] - 8:
            print('SPCHECK gb %d: SP %04X at gbd_leave, %04X expected' % (st['gbframes'], sp, _spc['sp'] - 8))
            if TRAIL is not None: print('last: ' + ' '.join('%05X' % a for a in list(TRAIL)[-400:]))
            uc.emu_stop()
    def h_w(uc, access, addr, size, value, _):
        sp0 = _spc.get('sp')
        if sp0 is not None and _spc.get('in') and sp0 <= addr < sp0 + 4:
            cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
            print('SPWRITE gb %d: %04X <- %X by %04X:%04X' % (st['gbframes'], addr, value, cs, ip))
            if os.environ.get('GBRUN_SPCODE'):
                a0 = (cs << 4) + ip - 0x20
                print('code %05X: %s' % (a0, bytes(uc.mem_read(a0, 0x40)).hex()))
                print('regs bx %04X bp %04X si %04X di %04X' % (uc.reg_read(UC_X86_REG_BX), uc.reg_read(UC_X86_REG_BP), uc.reg_read(UC_X86_REG_SI), uc.reg_read(UC_X86_REG_DI)))
            if TRAIL is not None: print('last: ' + ' '.join('%05X' % a for a in list(TRAIL)[-60:]))
    _ent = h_enter
    def h_enter(uc, addr, size, _): _ent(uc, addr, size, _); _spc['in'] = 1
    _lv = h_leave
    def h_leave(uc, addr, size, _): _spc['in'] = 0; _lv(uc, addr, size, _)
    uc.hook_add(UC_HOOK_MEM_WRITE, h_w, None, 0xF000, 0xF800)
    uc.hook_add(UC_HOOK_CODE, h_enter, None, syms['gbd_enter'], syms['gbd_enter'])
    uc.hook_add(UC_HOOK_CODE, h_leave, None, syms['gbd_leave'], syms['gbd_leave'])
# GBRUN_WATCH=addr[,addr]: writes to those internal RAM bytes (hex), who and when
if os.environ.get('GBRUN_WATCH'):
    _wa = [int(x, 16) for x in os.environ['GBRUN_WATCH'].split(',')]
    def h_watch(uc, access, addr, size, value, _):
        cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
        g = syms['gb'] & 0xFFFF
        m = uc.mem_read(g, 12)
        print('WATCH gb %d: %04X <- %X (%d) by %04X:%04X gbpc %04X bx %04X bp %04X si %04X' % (st['gbframes'], addr, value, size, cs, ip, m[10] | m[11] << 8, uc.reg_read(UC_X86_REG_BX), uc.reg_read(UC_X86_REG_BP), uc.reg_read(UC_X86_REG_SI)))
    for a in _wa: uc.hook_add(UC_HOOK_MEM_WRITE, h_watch, None, a, a)
# GBRUN_WVAL=hex: writes of that byte by translated code (code segments 5000h-CFFFh) anywhere
if os.environ.get('GBRUN_WVAL'):
    _wv = int(os.environ['GBRUN_WVAL'], 16)
    def h_wv(uc, access, addr, size, value, _):
        cs = uc.reg_read(UC_X86_REG_CS)
        if size == 1 and value == _wv and st['gbframes'] < 2 and not (0x9000 <= addr < 0xD000):
            ip = uc.reg_read(UC_X86_REG_IP)
            print('WVAL gb %d: %04X <- %X by %04X:%04X si %04X bx %04X' % (st['gbframes'], addr, value, cs, ip, uc.reg_read(UC_X86_REG_SI), uc.reg_read(UC_X86_REG_BX)))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_wv, None, 0, 0xFFFF)
# GBRUN_WATCHR=lo,hi: writes into that internal RAM range by the plugin's own code (segments E000h up), after the first Game Boy frame starts
if os.environ.get('GBRUN_WATCHR'):
    _lo, _hi = [int(x, 16) for x in os.environ['GBRUN_WATCHR'].split(',')]
    _wn = [0]
    def h_wr(uc, access, addr, size, value, _):
        cs = uc.reg_read(UC_X86_REG_CS)
        if cs >= 0xE000 and _wn[0] < 400:
            _wn[0] += 1
            ip = uc.reg_read(UC_X86_REG_IP)
            print('WATCHR gb %d: %04X <- %X (%d) by %04X:%04X (%05X)' % (st['gbframes'], addr, value, size, cs, ip, (cs << 4) + ip))
    uc.hook_add(UC_HOOK_MEM_WRITE, h_wr, None, _lo, _hi)
    def h_started(uc, addr, size, _): st['started'] = 1
    uc.hook_add(UC_HOOK_CODE, h_started, None, syms['gbd_enter'], syms['gbd_enter'])
# GBRUN_ROCODE=1: the bytes of the ROM's translated code (segments 5-B of
# every region, banks 45h-7Bh) written from the game's first block on -
# an image for a cartridge with no RAM there may write none (GB-AOT.md)
ROCODE = {}
if os.environ.get('GBRUN_ROCODE'):
    def h_rocode(uc, addr, size, _):
        if not ROCODE:
            for r in (4, 5, 6, 7):
                for sg in range(5, 0xC): ROCODE[r << 4 | sg] = psram[r << 4 | sg].raw
    uc.hook_add(UC_HOOK_CODE, h_rocode, None, syms['gbd_enter'], syms['gbd_enter'])
# GBRUN_PCLOG=n: the Game Boy PC at each of the first n entries into translated code (and A, HL)
if os.environ.get('GBRUN_PCLOG'):
    _pn = [int(os.environ['GBRUN_PCLOG'])]
    def h_pcl(uc, addr, size, _):
        if _pn[0] <= 0: return
        _pn[0] -= 1
        g = syms['gb'] & 0xFFFF
        m = uc.mem_read(g, 18)
        print('PCLOG %d %s bank %d' % (st['gbframes'], bytes(m[:12]).hex(), m[16] | m[17] << 8))
    uc.hook_add(UC_HOOK_CODE, h_pcl, None, syms['gbd_enter'], syms['gbd_enter'])
callers = None
if os.environ.get('GBRUN_CALLERS') and CYCLES:
    # GBRUN_CALLERS=function: who calls it (far calls), and its first argument (AX)
    import collections as _c
    callers = _c.Counter()
    def h_call(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        sp = uc.reg_read(UC_X86_REG_SP)
        ip, cs = int.from_bytes(uc.mem_read(sp, 2), 'little'), int.from_bytes(uc.mem_read(sp + 2, 2), 'little')
        if addr == syms.get('gbd_enter'):
            # (the dispatcher entering a block: the Game Boy's PC)
            g = syms['gb']; m = uc.mem_read(g, 12)
            callers['enter', '%04X' % (m[10] | m[11] << 8)] += 1
        else:
            if os.environ['GBRUN_CALLERS'] == 'gb_cart_write':
                # (the register written, by 2000h, and the value)
                callers['%04X' % (uc.reg_read(UC_X86_REG_AX) & 0xE000), '%02X' % (uc.reg_read(UC_X86_REG_DX) & 0xFF)] += 1
            elif os.environ['GBRUN_CALLERS'] == 'gbf_io_write':
                # (the register and how many times)
                callers['FF%02X' % (uc.reg_read(UC_X86_REG_AX) & 0xFF), ''] += 1
            else:
                callers[where((cs << 4) + ip), '%04X' % (uc.reg_read(UC_X86_REG_AX) & 0xFFF0)] += 1
    a0 = syms[os.environ['GBRUN_CALLERS']]
    uc.hook_add(UC_HOOK_CODE, h_call, None, a0, a0)
if os.environ.get('GBRUN_ENTER'):
    # GBRUN_ENTER=from-to: in those Game Boy frames, every entry of the
    # recompiled code from the dispatcher: the address and the frame's cycle
    e0, e1 = [int(x) for x in os.environ['GBRUN_ENTER'].split('-')]
    def h_en(uc, addr, size, _):
        if not e0 <= st['gbframes'] <= e1: return
        r = lambda n, k=2, sg=False: int.from_bytes(uc.mem_read(syms[n] & 0xFFFF, k), 'little', signed=sg)
        pos = (r('gbf_ev_pos') - r('gbf_cyc', 2, True)) % 17556
        m = uc.mem_read(syms['gb'] & 0xFFFF, 12)
        print('E %d pc=%04X pos=%d line=%d cyc=%d' % (st['gbframes'], m[10] | m[11] << 8, pos, pos // 114, r('gbf_cyc', 2, True)))
    uc.hook_add(UC_HOOK_CODE, h_en, None, syms['gbd_enter'], syms['gbd_enter'])
    # (and the interpreter's instructions, "S": gb_step)
    def h_es(uc, addr, size, _):
        if not e0 <= st['gbframes'] <= e1: return
        r = lambda n, k=2, sg=False: int.from_bytes(uc.mem_read(syms[n] & 0xFFFF, k), 'little', signed=sg)
        m = uc.mem_read(syms['gb'] & 0xFFFF, 12)
        print('S %d pc=%04X gbf_cyc=%d' % (st['gbframes'], m[10] | m[11] << 8, r('gbf_cyc', 2, True)))
    uc.hook_add(UC_HOOK_CODE, h_es, None, syms['gb_step'], syms['gb_step'])
if os.environ.get('GBRUN_TRANS'):
    # GBRUN_TRANS=frame: from that Game Boy frame on, every block translated:
    # its address, is it code in RAM, the ROM banks' keys, flushes so far
    def h_tr(uc, addr, size, _):
        if st['gbframes'] < int(os.environ['GBRUN_TRANS']): return
        r = lambda n, k=2: int.from_bytes(uc.mem_read(syms[n] & 0xFFFF, k), 'little')
        print('T %d pc=%04X ram=%d key0=%d keyx=%d flushes=%d at %04X:%04X' % (st['gbframes'], r('blk_pc'), r('in_ram', 1), r('drc_key0'), r('drc_keyx'), r('drc_flushes'), r('code_seg'), r('code_top')))
    uc.hook_add(UC_HOOK_CODE, h_tr, None, syms['translate_block'], syms['translate_block'])
if os.environ.get('GBRUN_BLKREG'):
    # GBRUN_BLKREG=pc (hex): the Game Boy registers each time the block
    # translated for that address is entered (BC DE HL A), 40 lines a frame at most
    bq = int(os.environ['GBRUN_BLKREG'], 16)
    bseen = {}
    def h_bq(uc, addr, size, _):
        k = st['gbframes']
        bseen[k] = bseen.get(k, 0) + 1
        if bseen[k] > 40: return
        print('B %d BC=%04X DE=%04X HL=%04X A=%02X' % (k, uc.reg_read(UC_X86_REG_CX), uc.reg_read(UC_X86_REG_DX), uc.reg_read(UC_X86_REG_BX), uc.reg_read(UC_X86_REG_AX) & 0xFF))
    def h_bt(uc, addr, size, _):
        r = lambda n, k=2: int.from_bytes(uc.mem_read(syms[n] & 0xFFFF, k), 'little')
        if r('blk_pc') == bq:
            a = r('code_seg') * 16 + r('code_top')
            uc.hook_add(UC_HOOK_CODE, h_bq, None, a, a)
    uc.hook_add(UC_HOOK_CODE, h_bt, None, syms['translate_block'], syms['translate_block'])
stubcalls = None
if os.environ.get('GBRUN_STUB') and CYCLES:
    # GBRUN_STUB=s_stat (a label of gb_drc_asm.s): the blocks whose code is
    # running when that routine is reached (the nearest return address in
    # translated code on the stack), with the Game Boy bytes they start with
    import collections as _c
    stubcalls = _c.Counter()
    soff = syms[os.environ['GBRUN_STUB']] - syms['drc_stubs']
    def h_stub(uc, addr, size, _):
        if st['frame'] < PROF_FROM: return
        sp = uc.reg_read(UC_X86_REG_SP)
        for k in range(0, 12, 2):
            r = int.from_bytes(uc.mem_read(sp + k, 2), 'little')
            if r >= stubs_n:
                stubcalls[addr >> 16, r] += 1
                break
    for seg in range(5, 13):
        uc.hook_add(UC_HOOK_CODE, h_stub, None, (seg << 16) + soff, (seg << 16) + soff)
if os.environ.get('GBRUN_OAMSAME') and 'gbv_sprites_asm' in syms:
    # GBRUN_OAMSAME=1: how many times the sprites are rebuilt with the OAM as it was the time before
    oam_st = [None, 0, 0]
    def h_oam(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        o = bytes(uc.mem_read(sprite_oam_base(iram.raw), 160))
        oam_st[2] += 1
        if o == oam_st[0]: oam_st[1] += 1
        oam_st[0] = o
    uc.hook_add(UC_HOOK_CODE, h_oam, None, syms['gbv_sprites_asm'], syms['gbv_sprites_asm'])
    import atexit as _ae
    _ae.register(lambda: print('sprites rebuilt %d times, %d with the OAM unchanged' % (oam_st[2], oam_st[1])))
if os.environ.get('GBRUN_DYNSITE') and CYCLES and 's_exit_dyn' in syms:
    # GBRUN_DYNSITE=1: the exits to an address not known when translated (RET, JP (HL)): how many go
    # where the same exit went the time before, and how many of those to the first ROM area
    import collections as _c4, atexit as _ae4
    dyn_last4 = {}; dyn_c4 = _c4.Counter()
    dyn_first4 = {}; dyn_fkey4 = {}; dyn_site_n4 = _c4.Counter(); dyn_site_t4 = _c4.defaultdict(set)
    dyn_tc4 = _c4.Counter(); dyn_second4 = {}
    # (GBRUN_DYNSITE=2: at s_lookup, where an exit goes once it has been somewhere else than the first time)
    dyn_offs = set(syms[n] - syms['drc_stubs'] for n in ((('s_lookup',) if os.environ['GBRUN_DYNSITE'] == '2' else ('s_exit_dyn', 's_exit_dyn_f'))))
    def h_dyn(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        site = prev_a[0]; t = uc.reg_read(UC_X86_REG_SI)
        dyn_c4['all'] += 1
        if dyn_last4.get(site) == t:
            dyn_c4['same as last'] += 1
            if t < 0x4000: dyn_c4['same as last, below 4000h'] += 1
        if t < 0x4000: dyn_c4['below 4000h'] += 1
        elif t < 0x8000: dyn_c4['4000h-7FFFh'] += 1
        else: dyn_c4['RAM'] += 1
        if site not in dyn_first4: dyn_first4[site] = t
        elif dyn_first4[site] == t:
            dyn_c4['same as first'] += 1
            if t >= 0x4000 and t < 0x8000 and (site & 0xFFFF) and dyn_fkey4.get(site) == int.from_bytes(uc.mem_read(syms['drc_keyx'] & 0xFFFF, 2), 'little'): dyn_c4['same as first, 4000h up, same bank'] += 1
        if site not in dyn_fkey4: dyn_fkey4[site] = int.from_bytes(uc.mem_read(syms['drc_keyx'] & 0xFFFF, 2), 'little')
        dyn_site_n4[site] += 1; dyn_site_t4[site].add(t)
        dyn_tc4[(site, t | int.from_bytes(uc.mem_read(syms['drc_keyx'] & 0xFFFF, 2), 'little') << 16 if 0x4000 <= t < 0x8000 else t)] += 1
        if site not in dyn_second4 and dyn_first4[site] != t: dyn_second4[site] = t
        if dyn_second4.get(site) == t: dyn_c4['the second place the exit went (a second entry)'] += 1
        dyn_last4[site] = t
    for seg in range(5, 13):
        for o in dyn_offs:
            uc.hook_add(UC_HOOK_CODE, h_dyn, None, (seg << 16) + o, (seg << 16) + o)
    _ae4.register(lambda: print('dynamic exits: ' + ', '.join('%s %d' % kv for kv in dyn_c4.most_common()) + ', sites %d' % len(dyn_last4)))
    _ae4.register(lambda: print('\n'.join('site %05X: %s' % (k, bytes(uc.mem_read(k - 28, 34)).hex()) for k, n in dyn_site_n4.most_common(8))))
    _ae4.register(lambda: print('dynamic exits, the sites: ' + '; '.join('%05X %d -> %s' % (k, n, ' '.join('%X:%d' % (t, c) for (s2, t), c in sorted(dyn_tc4.items(), key=lambda kv: -kv[1]) if s2 == k)[:60]) for k, n in dyn_site_n4.most_common(14))))
    _ae4.register(lambda: print('dynamic exits by site (times, targets): ' + ' '.join('%d/%d' % (n, len(dyn_site_t4[k])) for k, n in dyn_site_n4.most_common(24))))
if os.environ.get('GBRUN_TRLOG') and 'translate_block' in syms and 'blk_pc' in syms:
    # GBRUN_TRLOG=1: every block translated from GBRUN_PROF_FROM on: the Game Boy frame, its address
    # and, for code in RAM, its first 24 bytes (what changes from one translation to the next)
    def h_trlog(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        pc = int.from_bytes(uc.mem_read(syms['blk_pc'] & 0xFFFF, 2), 'little')
        b = bytes(uc.mem_read(pc - 0x6000, 24)).hex() if pc >= 0xC000 else ''
        print('TR %d %04X %s' % (st['gbframes'], pc, b))
    uc.hook_add(UC_HOOK_CODE, h_trlog, None, syms['translate_block'], syms['translate_block'])
if os.environ.get('GBRUN_STUBS') and CYCLES and 'drc_stubs' in syms:
    # GBRUN_STUBS=1: how many times each routine of gb_drc_asm.s is entered at its label, a Game Boy frame
    import collections as _c5, atexit as _ae5
    stub_n = _c5.Counter()
    s0 = syms['drc_stubs']; s1 = syms['drc_stubs_end']
    stub_ent = {a - s0: n for n, a in syms.items() if n and s0 <= a < s1}
    def h_stub(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        stub_n[stub_ent[addr & 0xFFFF]] += 1
    for seg in range(5, 13):
        for o in stub_ent:
            uc.hook_add(UC_HOOK_CODE, h_stub, None, (seg << 16) + o, (seg << 16) + o)
    def _stub_out():
        f = max(1, (st['gbframes'] if GBTIME else st['frame']) - PROF_FROM)
        print('routines entered a frame: ' + ', '.join('%s %.0f' % (k, v / f) for k, v in stub_n.most_common(40)))
    _ae5.register(_stub_out)
if os.environ.get('GBRUN_RAMPC') and 's_lookup_ram' in syms:
    # GBRUN_RAMPC=1: the addresses in the Game Boy's RAM s_lookup_ram is entered for (SI), a frame
    import collections as _c7, atexit as _ae7
    ram_n = _c7.Counter()
    _ro = syms['s_lookup_ram'] - syms['drc_stubs']
    def h_rampc(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        ram_n[uc.reg_read(UC_X86_REG_SI)] += 1
    for seg in range(5, 13): uc.hook_add(UC_HOOK_CODE, h_rampc, None, (seg << 16) + _ro, (seg << 16) + _ro)
    def _ram_out():
        f = max(1, (st['gbframes'] if GBTIME else st['frame']) - PROF_FROM)
        print('code in RAM entered a frame: ' + ', '.join('%04X %.1f' % (k, v / f) for k, v in ram_n.most_common(24)))
    _ae7.register(_ram_out)
if os.environ.get('GBRUN_SPRHASH') and 'gbv_sprites_asm' in syms:
    # GBRUN_SPRHASH=1: the WonderSwan's sprite table (5800h, 512 bytes) as it is each time gbv_sprites_asm
    # is entered - what the call before left - all of them in one checksum (the same from two builds: the
    # same sprites, in the same order, every frame)
    import atexit as _ae6
    sprh = [0, 0]
    def h_sprh(uc, addr, size, _):
        sprh[0] = zlib.crc32(bytes(uc.mem_read(0x5800, 512)), sprh[0]); sprh[1] += 1
    uc.hook_add(UC_HOOK_CODE, h_sprh, None, syms['gbv_sprites_asm'], syms['gbv_sprites_asm'])
    _ae6.register(lambda: print('sprite tables: %d, checksum %08X' % (sprh[1], sprh[0])))
wrt_hist = None
if os.environ.get('GBRUN_WRT') and CYCLES:
    # GBRUN_WRT=1: the addresses written through s_wrt, by 800h
    import collections as _c
    wrt_hist = _c.Counter()
    woff = syms['s_wrt'] - syms['drc_stubs']
    def h_wrt(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        wrt_hist[uc.reg_read(UC_X86_REG_SI) & 0xF800] += 1
    for seg in range(5, 13):
        uc.hook_add(UC_HOOK_CODE, h_wrt, None, (seg << 16) + woff, (seg << 16) + woff)
    # (and those read through s_rd and s_rdt)
    rd_hist = _c.Counter()
    def h_rdh(uc, addr, size, _):
        if (st['gbframes'] if GBTIME else st['frame']) < PROF_FROM: return
        rd_hist[uc.reg_read(UC_X86_REG_SI) & 0xF800] += 1
    for nm in ('s_rd', 's_rdt'):
        if nm in syms:
            roff = syms[nm] - syms['drc_stubs']
            for seg in range(5, 13):
                uc.hook_add(UC_HOOK_CODE, h_rdh, None, (seg << 16) + roff, (seg << 16) + roff)
if os.environ.get('GBRUN_SLOW') and 's_exit_slow' in syms:
    # GBRUN_SLOW=from-to: in those Game Boy frames, why the routine that leaves a block went to the dispatcher
    import collections as _c
    slow = _c.Counter()
    s0, s1 = [int(x) for x in os.environ['GBRUN_SLOW'].split('-')]
    soff2 = syms['s_exit_slow'] - syms['drc_stubs']
    def h_slow(uc, addr, size, _):
        if not s0 <= st['gbframes'] <= s1: return
        r = lambda n, k=2, sg=False: int.from_bytes(uc.mem_read(syms[n] & 0xFFFF, k), 'little', signed=sg)
        g = syms['gb'] & 0xFFFF; m = uc.mem_read(g, 52)
        slow['pc=%04X ei=%d interp=%d halted=%d cyc%s link=%d fdone=%d ime=%d sp=%04X' % (m[10] | m[11] << 8, r('drc_ei', 1), r('drc_interp', 1), m[20], '>0' if r('gbf_cyc', 2, True) > 0 else '<=0', r('drc_link') != 0, m[51], m[18], uc.reg_read(UC_X86_REG_BP))] += 1
    for seg in range(5, 13):
        uc.hook_add(UC_HOOK_CODE, h_slow, None, (seg << 16) + soff2, (seg << 16) + soff2)
    import atexit
    atexit.register(lambda: [print('  slow %6d  %s' % (v, k)) for k, v in slow.most_common(16)])
if os.environ.get('GBRUN_FS'):
    import atexit
    atexit.register(lambda: print('FRAMESKIP %s: %d of %d Game Boy frames with their picture left out, %d in a row at most'
                                  % (os.environ['GBRUN_FS'], st.get('fs_out', 0), st['gbframes'], st.get('fs_longest', 0))))
if os.environ.get('GBRUN_PACE'):
    # GBRUN_PACE=from-to: in those Game Boy frames, at gbv_wait's entry: the WonderSwan's time in lines, next_at, line_base, list_ready
    p0, p1 = [int(x) for x in os.environ['GBRUN_PACE'].split('-')]
    def h_pace(uc, addr, size, _):
        if not p0 <= st['gbframes'] <= p1: return
        r = lambda n, k=2: int.from_bytes(uc.mem_read(syms[n] & 0xFFFF, k), 'little')
        print('P %d ws %d line %d next_at %d line_base %d ready %d' % (st['gbframes'], st['frame'], st['line'], r('next_at'), r('line_base'), r('list_ready', 1)))
    uc.hook_add(UC_HOOK_CODE, h_pace, None, syms['gbv_wait'], syms['gbv_wait'])
e = f['e_entry'] & 0xFFFFF
uc.reg_write(UC_X86_REG_CS, 0xF000); uc.reg_write(UC_X86_REG_IP, e - 0xF0000)
uc.reg_write(UC_X86_REG_SS, 0); uc.reg_write(UC_X86_REG_SP, 0x4000)
line_ports = [None] * 144
# GBRUN_KIT=1: <out>-kit.ppm at the end (and GBRUN_KIT=n,m...: <out>-kit-n.ppm at those Game Boy frames)
LMLOSS = bool(os.environ.get('GBRUN_LMLOSS'))
KIT = None
if os.environ.get('GBRUN_KIT'):
    KIT = {'rows': [None] * 144, 'at': set(int(x) for x in os.environ['GBRUN_KIT'].split(',') if int(x) > 1)}
def kit_write(name):
    mem, rows, spr = KIT['done']
    out = []
    for r in rows:
        if r is None: out.append(bytes(224 * 3)); continue
        p, pal, y = r
        m = mem
        if spr:
            b, tb, f5, f6 = spr
            m = mem[:b] + tb + mem[b + 512:]
            p = bytearray(p); p[4] = b >> 9; p[5] = f5; p[6] = f6; p = bytes(p)
        out.append(render_line(m, p, y, pal) if y < 144 else bytes(224 * 3))
    open(name, 'wb').write(b'P6\n224 144\n255\n' + b''.join(out))
line_pals = [None] * 144
SPRLATCH = [None, None] if os.environ.get('GBRUN_SPRLATCH') else None     # GBRUN_SPRLATCH=1: the pictures with the sprites as the WonderSwan takes them, at line 142 of the frame before
END_SHOT = GBTIME and OUT    # (by Game Boy frames: the picture at the end, PREFIX-end.ppm)
last_pic = [None]
snd_frames = []
work_frame = 0; last_gb = 0; last_work = 0
while (GBTIME or st['frame'] < FRAMES) and not st['fail'] and not st.get('stop'):
    if UNRLOG is not None and not _unr_set[0] and st['frame'] == 500: unr_arm()
    # one line. It is drawn as the ports and the palettes are when it
    # starts: the line interrupt of line K is served while K is being
    # drawn and what it changes shows from K + 1 (the other plugins set
    # theirs a line early for that, and so does gb_video.c)
    y = st['line']
    if y == 8 and os.environ.get('GBRUN_SCROLL'): st['scroll8'] = ports[0x12]
    if y == 100 and os.environ.get('GBRUN_SCROLL'):
        # GBRUN_SCROLL=1: at each WonderSwan frame (its line 100) screen 2's X scroll, the first sprite's X and the Game Boy frames done: how evenly a scrolling game moves
        t = (ports[4] & 0x3F) << 9
        print('S %d gb %d scroll %d spr0 %d,%d top %d' % (st['frame'], st['gbframes'], ports[0x12], iram.raw[t + 3][0] if isinstance(iram.raw[t + 3], bytes) else iram.raw[t + 3], iram.raw[t + 2][0] if isinstance(iram.raw[t + 2], bytes) else iram.raw[t + 2], st.get('scroll8', -1)) + ((' list %04X lines %d %d %d ready %d raw_n %d' % ((lambda lp: (lp, iram.raw[lp][0] if isinstance(iram.raw[lp], bytes) else iram.raw[lp], iram.raw[lp + 16][0] if isinstance(iram.raw[lp + 16], bytes) else iram.raw[lp + 16], iram.raw[lp + 32][0] if isinstance(iram.raw[lp + 32], bytes) else iram.raw[lp + 32]))(int.from_bytes(iram.raw[syms['list_shown'] & 0xFFFF:(syms['list_shown'] & 0xFFFF) + 2], 'little')) + (iram.raw[syms['list_ready'] & 0xFFFF][0] if isinstance(iram.raw[syms['list_ready'] & 0xFFFF], bytes) else iram.raw[syms['list_ready'] & 0xFFFF], iram.raw[syms.get('raw_n', syms.get('gbv_raw_n')) & 0xFFFF][0] if isinstance(iram.raw[syms.get('raw_n', syms.get('gbv_raw_n')) & 0xFFFF], bytes) else iram.raw[syms.get('raw_n', syms.get('gbv_raw_n')) & 0xFFFF]))) if 'list_shown' in syms else ''))
    y = st['line']
    if KIT is not None:
        # GBRUN_KIT: the picture as an IPS kit on a SwanCrystal takes it
        # (ws/refresh.h) - the 144 lines that start 4 lines after line
        # 155, whatever the line counter says they are; the sprites as
        # taken at the line 142 before that
        if y == 142: KIT['next'] = ((ports[4] & 0x3F) << 9, bytes(iram.raw[((ports[4] & 0x3F) << 9):((ports[4] & 0x3F) << 9) + 512]), ports[5], ports[6])
        if y == 155: KIT['k'] = -4; KIT['spr'] = KIT.get('next')
        k = KIT.get('k')
        if k is not None:
            if 0 <= k < 144:
                KIT['rows'][k] = (bytes(ports), [int.from_bytes(iram.raw[0xFE00 + i * 2:0xFE02 + i * 2], 'little') for i in range(256)], y)
            KIT['k'] = k + 1
            if k + 1 == 144:
                KIT['k'] = None
                KIT['done'] = (bytes(iram.raw), list(KIT['rows']), KIT['spr'])
                if st['gbframes'] in KIT['at']:
                    KIT['at'].discard(st['gbframes'])
                    kit_write('%s-kit-%05d.ppm' % (OUT, st['gbframes']))
    _sf = st['gbframes'] if GBTIME and os.environ.get('GBRUN_SHOTS_GB') else st['frame']
    if y < 144 and (_sf in SHOTS or END_SHOT):
        line_ports[y] = bytes(ports)
        line_pals[y] = [int.from_bytes(iram.raw[0xFE00 + i * 2:0xFE02 + i * 2], 'little') for i in range(256)]
    if not st['halted']:
        cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
        if HW_FROM and not cyc_on[0] and st['gbframes'] >= HW_FROM:
            # (GBRUN_HW_FROM: the cycles from here)
            cyc_on[0] = True
            cyc[0] = cyc[1] = st['work']
            uc.hook_add(UC_HOOK_CODE, h_cyc)
        try:
            if cyc_on[0]:
                cyc[1] += 256
                if cyc[0] < cyc[1]: uc.emu_start((cs << 4) + ip, 0xFFFFFFFF)
            else:
                uc.emu_start((cs << 4) + ip, 0xFFFFFFFF, count=PRE_INSNS if HW_FROM else LINE_INSNS)
        except UcError as x:
            cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
            print('stopped: %s at %04X:%04X (port C0h %02X)' % (x, cs, ip, C0[0]))
            if TRAIL is not None:
                print('last: ' + ' '.join('%05X' % a for a in TRAIL))
                for a in sorted(set(a & ~0xF for a in TRAIL)):
                    print('%05X: %s' % (a, uc.mem_read(a, 16).hex(' ')))
            break
        st['work'] = cyc[0] if cyc_on[0] else st['work'] + LINE_INSNS
        cs = uc.reg_read(UC_X86_REG_CS); ip = uc.reg_read(UC_X86_REG_IP)
        if ((cs << 4) + ip - 1) & 0xFFFFF in HLTS:
            # (Unicorn stops after a HLT: wait for an interrupt)
            st['halted'] = True
    y = st['line']
    st['line'] = (y + 1) % (ports[0x16] + 1 if ports[0x16] else 159)   # (LCD_VTOTAL: refresh.h)
    y = st['line']
    if y == 0 and 'list_shown' in syms and os.environ.get('GBRUN_TRUTH'):
        ls = bytes(iram.raw[syms['list_shown'] & 0xFFFF:(syms['list_shown'] & 0xFFFF) + 2])
        if ls != truth['shown']:
            truth['shown'] = ls
            if truth['fifo']: truth['cur'] = truth['fifo'].pop(0)
    if y == 142 and SPRLATCH is not None:
        # (the WonderSwan copies the sprites' table, and takes their first and count, at line 142: the next frame's sprites)
        b = (ports[4] & 0x3F) << 9
        SPRLATCH[0] = SPRLATCH[1]; SPRLATCH[1] = (b, bytes(iram.raw[b:b + 512]), ports[5], ports[6])
    if y == 144:
        if _sf in SHOTS and OUT and line_ports[0] is not None:
            SHOTS.discard(_sf)
            mem = bytes(iram.raw)
            if SPRLATCH is not None and SPRLATCH[0]:
                b, tb, f5, f6 = SPRLATCH[0]
                mem = mem[:b] + tb + mem[b + 512:]
                for i in range(144):
                    lp = bytearray(line_ports[i]); lp[4] = b >> 9; lp[5] = f5; lp[6] = f6; line_ports[i] = bytes(lp)
            assert line_ports[0][0x60] & 0xE0 in (0x80, 0xC0), 'not a color mode'
            img = b''.join(render_line(mem, line_ports[i], i, line_pals[i]) for i in range(144))
            if os.environ.get('GBRUN_SHOTSYMS'):
                print('SYMS %d %s' % (st['frame'], ' '.join('%s=%04X' % (k, _w(k)) for k in os.environ['GBRUN_SHOTSYMS'].split(','))))
                if os.environ.get('GBRUN_SHOTLIST'):
                    for nm_ in ('list_shown', 'list_made'):
                        b_ = bytes(psram[LB(0xD)].raw[_w(nm_):_w(nm_) + 16 * 5])
                        print('LIST %s %s' % (nm_, ' | '.join(b_[i:i + 8].hex() for i in range(0, len(b_), 16))))
                    print('RAW %s' % ' | '.join(bytes(iram.raw[0xF800 + i * 8:0xF807 + i * 8]).hex() for i in range(5)))
            if os.environ.get('GBRUN_SHOTPORTS'):
                for i in (0, 72, 143): print('SHOT %d line %d ports %s 60=%02X pal0 %s' % (st['frame'], i, bytes(line_ports[i][0:0x14]).hex(), line_ports[i][0x60], ' '.join('%03X' % c for c in line_pals[i][0:16])))
            if os.environ.get('GBRUN_SHOTSPR'):
                # GBRUN_SHOTSPR=x0,x1: the WS sprites with X in that range at the shot: tile, flips, palette, Y, X
                _x0, _x1 = (int(v) for v in os.environ['GBRUN_SHOTSPR'].split(','))
                _t = bytes(iram.raw[0x3800:0x3A00]); _sp = []
                for i_ in range(128):
                    w_ = _t[i_ * 4] | _t[i_ * 4 + 1] << 8
                    if _x0 <= _t[i_ * 4 + 3] < _x1 and _t[i_ * 4 + 2] < 150:
                        _tc = zlib.crc32(bytes(iram.raw[0x4000 + (w_ & 0x1FF) * 32:0x4020 + (w_ & 0x1FF) * 32])) & 0xFFFF
                        _sp.append('%d:t%03d/%04X%s%s p%d y%d x%d' % (i_, w_ & 0x1FF, _tc, 'H' if w_ & 0x4000 else '-', 'V' if w_ & 0x8000 else '-', (w_ >> 9) & 7, _t[i_ * 4 + 2], _t[i_ * 4 + 3]))
                print('SPR %d %s' % (_sf, ' '.join(_sp)))
            open('%s-%04d.ppm' % (OUT, _sf), 'wb').write(b'P6\n224 144\n255\n' + img)
            if truth['cur'] and truth['cur'][1]:
                m2 = mem[:0x2000] + truth['cur'][1] + mem[0x3800:]
                img2 = b''.join(render_line(m2, line_ports[i], i, line_pals[i]) for i in range(144))
                m3 = bytearray(mem); t0 = (line_ports[0][4] & 0x3F) << 9
                for i in range(128):
                    t = (mem[t0 + i * 4] | mem[t0 + i * 4 + 1] << 8) & 0x1FF
                    if t < 384: m3[0x2000 + t * 16:0x2010 + t * 16] = truth['cur'][1][t * 16:t * 16 + 16]
                img3 = b''.join(render_line(bytes(m3), line_ports[i], i, line_pals[i]) for i in range(144))
                print('T ws %d gb %d all %d spr %d on %d left %d' % (st['frame'], truth['cur'][0], sum(1 for i in range(0, len(img), 3) if img[i] != img2[i]), sum(1 for i in range(0, len(img), 3) if img[i] != img3[i]), _b('gbv_tq_on'), _b('tq_left')))
        if os.environ.get('GBRUN_SOUND'):
            snd_frames.append((bytes(ports[0x80:0x92]), bytes(iram.raw[(ports[0x8F] << 6):(ports[0x8F] << 6) + 64])))
        if END_SHOT and line_ports[143] is not None:
            last_pic[0] = (bytes(iram.raw), list(line_ports), list(line_pals))
        st['pend'] |= 0x40
        st['frame'] += 1
        if not GBTIME and st['frame'] in KEYS: st['keys'] = KEYS[st['frame']]
        if not GBTIME and CYCLES and st['frame'] == PROF_FROM:
            # (every count the report divides by starts here too, as with
            # GBRUN_GBTIME: the calls, the blocks' entries, the function's
            # and the kinds were counted from the start)
            prof.clear(); hot.clear(); prof_gb0[0] = st['gbframes']
            hcnt.clear(); fhot.clear(); fcnt.clear()
            if CALLS is not None: CALLS.clear()
            if KIND is not None: KIND.clear()
        if st['frame'] % 75 == 0:
            g = st['gbframes'] - last_gb
            print('frame %d: %d Game Boy frames (%.1f a second), %d %s each' % (st['frame'], st['gbframes'], g * 75.47 / 75, (st['work'] - last_work) // max(g, 1), UNIT))
            last_gb = st['gbframes']; last_work = st['work']
    if y == ports[3]:
        # (GBRUN_LMLOSS=1: a line match at the line after another's is lost, as on
        # the console when the first one's interrupt takes most of a line - GB-IPS.md)
        if not (LMLOSS and st.get('lm_n') == st.get('ln', 0) - 1): st['pend'] |= 0x10
        st['lm_n'] = st.get('ln', 0)
    st['ln'] = st.get('ln', 0) + 1
    en = st['pend'] & ports[0xB2]
    for n in (7, 6, 5, 4, 3, 2, 1, 0):
        if en >> n & 1:
            irq(n); break
if os.environ.get('GBRUN_TEXT'):
    # the Game Boy's background map as text (test ROMs with a font at its ASCII places)
    mem, _, _, _, io = gbmem(iram.raw)
    base = 0x1C00 if io[0x40] & 8 else 0x1800
    for r in range(18):
        t = ''.join(chr(c) if 32 <= c < 127 else ' ' for c in mem[base + r * 32:base + r * 32 + 20]).rstrip()
        if t: print(t)
if KIT is not None and KIT.get('done'): kit_write('%s-kit.ppm' % OUT)
if END_SHOT and last_pic[0]:
    mem, lp, lpal = last_pic[0]
    open('%s-end.ppm' % OUT, 'wb').write(b'P6\n224 144\n255\n' + b''.join(render_line(mem, lp[i], i, lpal[i]) for i in range(144)))
if os.environ.get('GBRUN_SOUND') and snd_frames:
    import numpy as np, wave as _w
    RATE = 24000; N = int(RATE / 75.47)
    out = np.zeros(len(snd_frames) * N); ph = [0.0] * 4
    rng = np.random.default_rng(1)
    for fi, (p, wt) in enumerate(snd_frames):
        mix = np.zeros(N)
        for c in range(4):
            if not (p[0x10] >> c & 1): continue
            n = (p[c * 2] | p[c * 2 + 1] << 8) & 0x7FF
            vol = ((p[8 + c] >> 4) + (p[8 + c] & 15)) / 30.0
            if c == 3 and p[0x10] & 0x80:
                mix += (rng.random(N) - 0.5) * vol
                continue
            freq = 3072000.0 / (2048 - n) / 32
            tab = np.array([(wt[c * 16 + i // 2] >> (4 * (i & 1))) & 15 for i in range(32)]) / 15.0 - 0.5
            idx = (ph[c] + np.arange(N) * freq * 32 / RATE)
            mix += tab[idx.astype(int) % 32] * vol
            ph[c] = (ph[c] + N * freq * 32 / RATE) % 32
        out[fi * N:(fi + 1) * N] = mix / 4
    w = _w.open(os.environ['GBRUN_SOUND'], 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
    w.writeframes((out * 28000).astype('<i2').tobytes()); w.close()
if os.environ.get('GBRUN_SYMS'):
    # GBRUN_SYMS=name,name,...: the plugin's variables (16 bits) at the end
    mem = bytes(iram.raw)
    print(' '.join('%s=%d' % (n, mem[syms[n] & 0xFFFF] | mem[(syms[n] & 0xFFFF) + 1] << 8) for n in os.environ['GBRUN_SYMS'].split(',')))
if os.environ.get('GBRUN_REGCMP') and IMAGE:
    # GBRUN_REGCMP=1: what every region of an image has the same (the first
    # area's blocks, the RAM's segment), each region's PSRAM bank against the
    # plugin's own region's. A join or a dynamic exit patched in one region
    # only is a short run; a long one is code a region has not (patch 488)
    m_ = bytes(iram.raw)
    # (gbcswan has the two at fixed places, gb_drc.h)
    lz_ = syms['drc_lz'] & 0xFFFF if 'drc_lz' in syms else 0xFC90
    rl_ = syms['drc_reg_list'] & 0xFFFF if 'drc_reg_list' in syms else 0xFDA0
    regs = list(m_[rl_:rl_ + m_[syms['drc_reg_n'] & 0xFFFF]])
    rx = m_[syms['drc_rx_seg'] & 0xFFFF]
    home = (m_[syms['drc_lin_hi'] & 0xFFFF] | m_[(syms['drc_lin_hi'] & 0xFFFF) + 1] << 8) >> 4
    mask = SEG_MASK[0] & 0xFF
    print('regions %s, their copies (drc_lz.ok) %s' % (' '.join('%X' % x for x in regs), m_[lz_:lz_ + 8].hex(' ')))
    for c0 in regs:
        if ((c0 << 4) & mask) == ((home << 4) & mask) or not rx: continue
        if not m_[lz_ + (c0 & 7)]: continue      # (no copy yet)
        for sg in list(range(5, rx)) + [0xC]:
            a_ = psram[((c0 << 4) | sg) & mask].raw; b_ = psram[((home << 4) | sg) & mask].raw
            runs = []; i_ = 0
            while i_ < 0x10000:
                if a_[i_] != b_[i_]:
                    j_ = i_
                    while j_ < 0x10000 and a_[j_:j_ + 4] != b_[j_:j_ + 4]: j_ += 1
                    runs.append((i_, j_ - i_)); i_ = j_
                else: i_ += 1
            if runs: print('region %X segment %X000h: %d runs differ, of 16 bytes or more: %s' % (c0, sg, len(runs), ' '.join('%04X+%d' % r for r in runs if r[1] >= 16) or 'none'))
    # and the tables, every region's (whole or not: aot_ram_entry writes
    # them all): the places that point into the last segment, C000h - how
    # many are past where the next block goes (blocks thrown away:
    # aot_rt_flush) and how many the plugin's own region's table has not
    import struct
    def rt_ents(c0):
        t_ = psram[((c0 << 4) | 4) & mask].raw; e_ = set()
        for i_ in range(8192):
            pc_, key_, off_, seg_ = struct.unpack_from('<HHHH', t_, i_ * 8)
            if key_ and seg_ == 0xC000 and (pc_, key_) != (0xFFFF, 0x7FFF): e_.add((pc_, key_, off_))
        return e_
    w_ = lambda n_: m_[syms[n_] & 0xFFFF] | m_[(syms[n_] & 0xFFFF) + 1] << 8
    top = w_('code_top') if w_('code_seg') == 0xC000 else 0x10000
    own = rt_ents(home)
    print('tables, places into C000h (next block at %04X, %d times emptied): %s' % (top & 0xFFFF, w_('drc_rt_flushes') if 'drc_rt_flushes' in syms else 0,
        ', '.join('region %X %d (past the end %d, not in the plugin\'s own %d)' % (c0, len(e_), sum(1 for x in e_ if x[2] >= top), len(e_ - own)) for c0 in regs for e_ in [rt_ents(c0)])))
if os.environ.get('GBRUN_PEEK'):
    # GBRUN_PEEK=addr,addr,...: bytes of the internal RAM at the end (hex)
    mem = bytes(iram.raw)
    print(' '.join('%s=%02X' % (a, mem[int(a, 16)]) for a in os.environ['GBRUN_PEEK'].split(',')))
if 'dreg' in syms:
    # (gbcswan's dynamic regions, patch 543 - gbc/ws/gb_drc.c: how many
    # have blocks, the one in view, where each one's next block goes, the
    # moves and the regions emptied alone, the banks each one has)
    _m = bytes(iram.raw); _d = syms['dreg'] & 0xFFFF
    def _w(n_): return _m[syms[n_] & 0xFFFF] | _m[(syms[n_] & 0xFFFF) + 1] << 8
    _reg = _m[0xB700:0xB800]
    print('dreg: n %d cur %d made %02X use %s seg %s full %s top %s; moves %d, region flushes %d, flushes %d, blocks %d, port C0h moves %d; banks by region %s' % (
        _m[_d], _m[_d + 1], _m[_d + 2], _m[_d + 3:_d + 7].hex(), _m[_d + 7:_d + 11].hex(), _m[_d + 11:_d + 15].hex(), _m[_d + 15:_d + 24].hex(),
        _w('drc_reg_moves'), _w('drc_reg_flushes'), _w('drc_flushes'), _w('drc_blocks'), st.get('c0_moves', 0),
        ' '.join('%d:%d' % (r_, sum(1 for x in _reg if x == r_)) for r_ in range(1, 5))))
    _c = psram[(0x73 ^ (0xC0 if _m[0xFDAE] else 0)) & 0xFF].raw[0xC000:0xC200]
    print('dreg: its banks to take %s units; the .dyn has %d blocks of the first area, by bank %s' % (
        ' '.join('%d' % (_m[_d + 24 + 2 * i_] | _m[_d + 25 + 2 * i_] << 8) for i_ in range(4)), _w('dyn_cnt0'),
        ' '.join('%02X:%d' % (b_, _c[2 * b_] | _c[2 * b_ + 1] << 8) for b_ in range(256) if _c[2 * b_] | _c[2 * b_ + 1])))
if GBTIME:
    # (the Game Boy's memory when its last frame ended: the same for two
    # builds that ran the same game, whatever the picture's frame of delay)
    import zlib
    g = gbmem(bytes(iram.raw))
    print('Game Boy memory: video %08X work %08X sprites %08X high %08X' % (zlib.crc32(g[0]), zlib.crc32(g[1]), zlib.crc32(g[2]), zlib.crc32(g[3])))
    # (the translator's work: the same blocks, byte for byte, from two builds?)
    if os.environ.get('GBRUN_CODEDUMP'): open(os.environ['GBRUN_CODEDUMP'], 'wb').write(b''.join(bytes(psram[LB(i)].raw) for i in range(4, 0xD)))
    print('translated: table %08X code %08X' % (zlib.crc32(bytes(psram[LB(4)].raw)), zlib.crc32(b''.join(bytes(psram[LB(i)].raw) for i in range(5, 0xD)))))
    print('blocks %s' % ', '.join('%s %d' % (n_[4:], int.from_bytes(uc.mem_read(syms[n_] & 0xFFFF, 2), 'little')) for n_ in ('drc_blocks', 'drc_flushes', 'drc_cold_fails') if n_ in syms))
    if GBC:
        # (tools/gb_scan.py reads this line: what an image is built for)
        print('Color: double speed in %d of %d Game Boy frames, work RAM banks %s, stack at D000h-DFFFh in %d' % (st.get('dblframes', 0), st['gbframes'], 'mapped' if uc.mem_read(syms['gbc_wmap'] & 0xFFFF, 1)[0] else 'copied', st.get('spdframes', 0)))
    if 'drc_aot_miss' in syms and syms.get('drc_aot') is not None:
        _m = int.from_bytes(uc.mem_read(syms['drc_aot_miss'] & 0xFFFF, 4), 'little')
        _a = uc.mem_read(syms['drc_aot'] & 0xFFFF, 1)[0]
        print('aot: mode %d, %d ROM misses run by the interpreter, %d region moves' % (_a, _m, st.get('c0_moves', 0)))
if vlines is not None:
    print('tiles written a Game Boy frame: most %d; frames by count: %s' % (max(len(v) for v in vtf.values()), sorted(_c2.Counter(len(v) for v in vtf.values()).items())))
    print('by frame:', ' '.join('%d:%d' % (f, len(v)) for f, v in sorted(vtf.items())))
    for t in sorted(vlines):
        c = vlines[t]; vis = sum(n for l, n in c.items() if l < 144)
        print('tile %3d: %5d writes, %5d in lines 0-143 (lines %s)' % (t, sum(c.values()), vis, ' '.join(str(l) for l in sorted(c)[:16])))
if ROCODE:
    _w = {k: sum(1 for x, y in zip(v, psram[k].raw) if x != y) for k, v in ROCODE.items()}
    print('code: %d bytes of the ROM\'s blocks written while the game ran%s' % (sum(_w.values()), ''.join(' (bank %02Xh: %d)' % (k, n) for k, n in sorted(_w.items()) if n)))
# GBRUN_PSEND=file: the PSRAM banks 0-7Fh at the end
if os.environ.get('GBRUN_PSEND'): open(os.environ['GBRUN_PSEND'], 'wb').write(b''.join(bytes(psram[i].raw) for i in range(0, 0x80)))
if st['fail']: print('fail: ' + st['fail'])
print('WS frames %d, Game Boy frames %d' % (st['frame'], st['gbframes']))
# (GBRUN_SND=1: the WonderSwan's channels on at the end, port 90h - off after the menu until patch 459)
if os.environ.get('GBRUN_SND'): print('sound: port 90h %02X' % ports[0x90])
if UNRLOG:
    for k, v in UNRLOG.most_common(30): print('UNR %s H=%02X dst=%02Xxx wraps=%d n=%d: %d' % (k + (v,)))
if CYCLES and FUNC and fhot:
    tot = sum(fhot.values())
    if os.environ.get('GBRUN_FUNCDUMP'):
        open(os.environ['GBRUN_FUNCDUMP'], 'w').write(''.join('%d %d %d\n' % (a - min(fhot), c, fcnt[a]) for a, c in sorted(fhot.items())))
    for a, n in sorted(fhot.most_common(40)):
        ins = next(_md.disasm(bytes(uc.mem_read(a, 8)), a))
        print('  %5.1f%%  x%-6d %05X  %s %s' % (100.0 * n / tot, fcnt[a], a, ins.mnemonic, ins.op_str))
if CYCLES and HOT and hot:
    if os.environ.get('GBRUN_JMPS'):
        # GBRUN_JMPS=1: the translated code's cycles by first opcode byte (EB: the short jumps over the slow ways)
        byop = collections.Counter(); nop = collections.Counter()
        for a_, n_ in hot.items():
            b_ = uc.mem_read(a_, 1)[0]
            byop[b_] += n_; nop[b_] += hcnt.get(a_, 0)
        t_ = sum(hot.values())
        print('translated code by opcode: ' + ' '.join('%02X:%.1f%%(x%d)' % (k, 100.0 * v / t_, nop[k]) for k, v in byop.most_common(14)))
    if os.environ.get('GBRUN_E9'):
        # GBRUN_E9=1: the jumps from block to block (E9 after "jle +5"), in V30MZ cycles a Game Boy frame
        # (the cycles are counted right; hcnt is not - it comes out some nine times too many): those at a
        # block's end (nothing jumps over the exit) and those of a conditional exit; the 20 that cost most
        fr_ = max(1, (st['gbframes'] if GBTIME else st['frame']) - PROF_FROM)
        e9 = []; tot_end = tot_side = tot_other = 0
        for a_, n_ in hot.items():
            if uc.mem_read(a_, 1)[0] != 0xE9: continue
            if bytes(uc.mem_read(a_ - 2, 2)) != b'\x7E\x05': tot_other += n_; continue
            pre = bytes(uc.mem_read(a_ - 16, 16)); side = 0
            for k in range(0, 13):
                if 0x70 <= pre[k] <= 0x7F and (a_ - 16 + k + 2 + pre[k + 1]) in (a_ + 30, a_ + 24): side = 1
            rel = int.from_bytes(uc.mem_read(a_ + 1, 2), 'little'); tgt = (a_ & 0xF0000) + ((a_ + 3 + rel) & 0xFFFF)
            if side: tot_side += n_
            else: tot_end += n_
            e9.append((n_, a_, tgt, side))
        e9.sort(reverse=True)
        print('jumps between blocks, cycles a frame: at a block\'s end %.0f, conditional exits %.0f, other E9 %.0f; all translated code %.0f' % (tot_end / fr_, tot_side / fr_, tot_other / fr_, sum(hot.values()) / fr_))
        print('  the 20 that cost most (cycles a frame, where, to, end or conditional): ' + ' '.join('%.0f:%05X>%05X:%s' % (n_ / fr_, a_, t_, 'c' if sd_ else 'e') for n_, a_, t_, sd_ in e9[:20]))
        eb_ = sum(n_ for a_, n_ in hot.items() if uc.mem_read(a_, 1)[0] == 0xEB); lahf_ = sum(n_ for a_, n_ in hot.items() if uc.mem_read(a_, 1)[0] == 0x9F and bytes(uc.mem_read(a_ + 1, 2)) == b'\x83\xEF')
        print('  jmp short (EB) %.0f cycles a frame; lahf just before "sub di, n" %.0f' % (eb_ / fr_, lahf_ / fr_))
        # (the accesses through a pointer, by where they went: the cycles of the instruction that does the
        # access on each way - "mov es, [drc_segtab]" for the ROM, the first "cmp bh/si" of the range test
        # for all of them, the call of s_rd/s_rdt/s_wrt for the routines')
        st_ = syms['drc_segtab'] & 0xFFFF; rs_ = syms.get('drc_ram_seg', 0) & 0xFFFF
        rom_ = sum(n_ for a_, n_ in hot.items() if bytes(uc.mem_read(a_, 2)) == b'\x8E\x06' and int.from_bytes(uc.mem_read(a_ + 2, 2), 'little') in (st_, st_ + 2))
        romt_ = sum(n_ for a_, n_ in hot.items() if bytes(uc.mem_read(a_, 3)) in (b'\xF6\xC7\x80', b'\xF7\xC6\x00'))
        cart_ = sum(n_ for a_, n_ in hot.items() if bytes(uc.mem_read(a_, 2)) == b'\x8E\x06' and int.from_bytes(uc.mem_read(a_ + 2, 2), 'little') == rs_)
        rng_ = sum(n_ for a_, n_ in hot.items() if bytes(uc.mem_read(a_, 3)) == b'\x80\xFF\xC0' or bytes(uc.mem_read(a_, 4)) == b'\x81\xFE\x00\xC0')
        print('  through a pointer, cycles a frame: the range test\'s first cmp %.0f (x 1/1.5 = accesses), "test bh, 80h" (not the RAM: ROM?) %.0f, mov es for the ROM %.0f, for the cartridge\'s RAM %.0f' % (rng_ / fr_, romt_ / fr_, rom_ / fr_, cart_ / fr_))
    tab = bytes(psram[LB(4)].raw)
    blocks = sorted((int.from_bytes(tab[i + 6:i + 8], 'little') >> 12, int.from_bytes(tab[i + 4:i + 6], 'little'),
        int.from_bytes(tab[i:i + 2], 'little'), int.from_bytes(tab[i + 2:i + 4], 'little')) for i in range(0, 8192 * 8, 8) if tab[i + 2] | tab[i + 3])
    keys = [(b[0], b[1]) for b in blocks]
    by = collections.Counter(); size = {}
    for a, n in hot.items():
        i = bisect.bisect_right(keys, (a >> 16, a & 0xFFFF)) - 1
        if i >= 0 and blocks[i][0] == a >> 16:
            by[blocks[i][2], blocks[i][3]] += n
    if os.environ.get('GBRUN_ONCE'):
        # GBRUN_ONCE=1: how many times each block was entered at its start (since GBRUN_PROF_FROM)
        h = collections.Counter(); cy = collections.Counter()
        for i, b in enumerate(blocks):
            n = hcnt.get((b[0] << 16) + b[1], 0)
            k = '0' if n == 0 else '1' if n == 1 else '2-3' if n < 4 else '4-9' if n < 10 else '10-99' if n < 100 else '100+'
            h[k] += 1
        print('blocks by times entered at their start: ' + ' '.join('%s:%d' % (k, h[k]) for k in ('0', '1', '2-3', '4-9', '10-99', '100+')) + ' of %d' % len(blocks))
    tot = sum(hot.values())
    if os.environ.get('GBRUN_HOTDIS'):
        # GBRUN_HOTDIS=n: the n hottest blocks' V30MZ code, each instruction's cycles
        import capstone
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_16)
        where_b = {(b[2], b[3]): (b[0], b[1]) for b in blocks}
        for (pc, key), n in by.most_common(int(os.environ['GBRUN_HOTDIS'])):
            seg, off = where_b[pc, key]
            i = keys.index((seg, off))
            end = blocks[i + 1][1] if i + 1 < len(blocks) and blocks[i + 1][0] == seg else off + 0x200
            print('--- block %04X key %d at %X:%04X, %d bytes' % (pc, key, seg, off, end - off))
            for ins in md.disasm(bytes(uc.mem_read((seg << 16) + off, min(end - off, 0x300))), off):
                print('  %7d  %04X  %-20s %s %s' % (hot.get((seg << 16) + ins.address, 0), ins.address, ins.bytes.hex(), ins.mnemonic, ins.op_str))
    for (pc, key), n in by.most_common(int(os.environ.get('GBRUN_HOTN', '8'))):
        a = pc if pc < 0x4000 else (key - 1) * 0x4000 + (pc - 0x4000)
        print('  %5.1f%% of translated code: block %04X (bank %d): %s' % (100.0 * n / tot, pc, key - 1, rom[a:a + 20].hex() if key < 0x8000 else 'RAM'))
if wrt_hist:
    print('s_wrt: ' + ' '.join('%04X:%d' % kv for kv in sorted(wrt_hist.items())))
if wrt_hist is not None and rd_hist:
    print('s_rd: ' + ' '.join('%04X:%d' % kv for kv in sorted(rd_hist.items())))
if stubcalls:
    tab = bytes(psram[LB(4)].raw)
    blocks = sorted((int.from_bytes(tab[i + 6:i + 8], 'little') >> 12, int.from_bytes(tab[i + 4:i + 6], 'little'),
        int.from_bytes(tab[i:i + 2], 'little'), int.from_bytes(tab[i + 2:i + 4], 'little')) for i in range(0, 8192 * 8, 8) if tab[i + 2] | tab[i + 3])
    by = collections.Counter()
    for (seg, r), n in stubcalls.items():
        best = None
        for b in blocks:
            if b[0] == seg and b[1] <= r: best = b
        if best: by[best[2], best[3]] += n
    for (pc, key), n in by.most_common(10):
        a = pc if pc < 0x4000 else (key - 1) * 0x4000 + (pc - 0x4000)
        print('  %6d  block %04X (bank %d): %s' % (n, pc, key - 1, rom[a:a + 14].hex() if key < 0x8000 else 'RAM'))
if callers:
    print('  calls: %d' % sum(callers.values()))
    for k, v in callers.most_common(12): print('  %6d  %s %s' % (v, k[0], k[1]))
if CYCLES and KIND:
    for g in 'TR':
        print('translated code' if g == 'T' else 'its routines')
        for k, v in KIND.most_common():
            if k[0] == g: print('  %5.1f%%  %s' % (100.0 * v / KIND[g + ' all'], k[2:]))
if CYCLES and st['gbframes']:
    # (not the wait for the frame's time, nor the wait for a list to be shown: HLT's cycles are not counted anyway)
    if not os.environ.get('GBRUN_KEEPWAIT'):
        for k in ('gbv_wait', 'gbv_now_lines'): prof.pop(k, None)
    tot = sum(prof.values())
    print('V30MZ cycles a Game Boy frame, from frame %d: %d (a WonderSwan frame has 40704, a Game Boy frame\'s time 51430)' % (PROF_FROM, tot // max(1, st['gbframes'] - prof_gb0[0])))
    for k, v in prof.most_common(40 if CALLS is not None else 14): print('  %5.1f%%  %s' % (100.0 * v / tot, k) + ('  %d calls, %d cycles each' % (CALLS[k], v // CALLS[k]) if CALLS is not None and CALLS[k] else ''))
if opmix:
    tot = sum(opmix.values())
    print('translated instructions: %d' % tot)
    print(' '.join('%s:%d' % ('??' if k < 0 else '%02X' % k if k < 256 else 'CB%02X' % (k & 255), v) for k, v in opmix.most_common()))
