#!/usr/bin/env python3
"""padsim.py - the menu's bootstub moving a ROM to the end of its banks
(src/bootstub/pad_image_in_memory.s), run as it is compiled.

A ROM whose size is not a power of two is not loaded where it runs: the
menu puts it in the PSRAM from bank 0 (a ROM patched in memory, one sent
over the serial link, and with "START+Y1 back to menu" every .ws/.wsc),
and the bootstub moves it up to the end of the next power of two - a file
of 6 MiB to banks 20h-7Fh - before it starts it. This runs that function
from build/bootstub.elf on a model of the PSRAM, the windows and the two
bank ports, with the progress bar as the bootstub sets it, and says how
many banks hold what they should.

    padsim.py build/bootstub.elf banks|bytes [progress bar's steps; 0: off]

(a number under 1000 is banks of 64 KiB, any other the file's size in bytes)

Patch 505: the function called progress_tick with the source bank in DX,
and came back from it with DX 0: one bank moved of 96."""
import sys, ctypes
from elftools.elf.elffile import ELFFile
from unicorn import *
from unicorn.x86_const import *
f = ELFFile(open(sys.argv[1], 'rb'))
size = int(sys.argv[2]); tick_max = int(sys.argv[3]) if len(sys.argv) > 3 else None
if size < 1000: size <<= 16
nb = (size + 0xFFFF) >> 16
syms = {y.name: y['st_value'] for y in f.get_section_by_name('.symtab').iter_symbols()}
uc = Uc(UC_ARCH_X86, UC_MODE_16)
iram = ctypes.create_string_buffer(0x10000)
uc.mem_map_ptr(0, 0x10000, 7, ctypes.addressof(iram))
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        uc.mem_write(s['sh_addr'] & 0xFFFF, s.data())
# the file's bytes: each its place in the file, folded; the rest of the PSRAM EEh
def at(i): return (i ^ (i >> 8) ^ (i >> 16) ^ 0x5A) & 0xFF
img = bytes(at(i) for i in range(size))
psram = [ctypes.create_string_buffer(img[b << 16:(b + 1) << 16].ljust(0x10000, b'\xEE'), 0x10000) for b in range(256)]
win = {}
bank = {'ram': 0, 'rom0': 0}
def remap():
    for base, k in ((0x10000, 'ram'), (0x20000, 'rom0')):
        b = psram[bank[k] & 0xFF]
        if win.get(base) is b: continue
        if base in win: uc.mem_unmap(base, 0x10000)
        uc.mem_map_ptr(base, 0x10000, 7, ctypes.addressof(b)); win[base] = b
remap()
log = []
def h_out(uc, port, size, value, _):
    port &= 0xFF
    if port == 0xD0: bank['ram'] = value; remap(); log.append('the RAM window on bank %02Xh' % value)
    elif port == 0xD2: bank['rom0'] = value; remap(); log.append('ROM window 0 on bank %02Xh' % value)
uc.hook_add(UC_HOOK_INSN, h_out, None, 1, 0, UC_X86_INS_OUT)
total = 0x10000
while total < size: total *= 2
real = total >> 16
# (main.c: progress_init(0, total_banks - start_bank), then pad_image_in_memory(size - 1, total_banks - 1))
uc.mem_write(syms['bank_count'], (0).to_bytes(2, 'little'))
uc.mem_write(syms['bank_count_max'], (real - ((total - size) >> 16) if tick_max is None else tick_max).to_bytes(2, 'little'))
last = size - 1
uc.reg_write(UC_X86_REG_AX, last & 0xFFFF); uc.reg_write(UC_X86_REG_DX, last >> 16); uc.reg_write(UC_X86_REG_CX, real - 1)
uc.reg_write(UC_X86_REG_SS, 0); uc.reg_write(UC_X86_REG_DS, 0); uc.reg_write(UC_X86_REG_SP, 0xF000)
uc.mem_write(0xF000, (0xFFF0).to_bytes(2, 'little'))    # (where it returns: a HLT)
uc.mem_write(0xFFF0, b'\xF4')
uc.reg_write(UC_X86_REG_CS, 0)
try: uc.emu_start(syms['pad_image_in_memory'], 0xFFF0, count=600000000)
except UcError as e: print('stopped:', e)
print('a file of %d bytes (%d banks), to end at bank %02Xh: its first byte at bank %02Xh, offset %04Xh' % (size, nb, real - 1, (total - size) >> 16, (total - size) & 0xFFFF))
for l in log[:6]: print('   ', l)
if len(log) > 6: print('    ... (the windows moved %d times)' % len(log))
mem = b''.join(psram[b].raw for b in range(real))
# by the file's banks, from its end: the last 64 KiB, the 64 KiB before...
right = wrong = 0; first = None
for e in range(size, 0, -0x10000):
    b0 = max(e - 0x10000, 0)
    if mem[total - size + b0:total - size + e] == img[b0:e]: right += 1
    else:
        wrong += 1
        if first is None: first = (b0, e - 1, (total - size + e - 1) >> 16)
print('    pieces of 64 KiB right: %d of %d%s' % (right, right + wrong, '' if not wrong else ' (from the end, the first wrong: the file\'s bytes %Xh-%Xh, at bank %02Xh)' % first))
sys.exit(1 if wrong else 0)
