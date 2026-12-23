#!/usr/bin/env python3
"""gbrelax.py - the conditional jumps of a build that the assembler made
long: a "jcc label" whose label is not within a short jump's reach comes
out as "jncc +3; jmp label", five bytes for two, with no message. The way
that went on from the jump then takes one (4 cycles on the WonderSwan's
CPU, the queue of code emptied) and what comes after is 3 bytes further
on, at the other parity. Patch 508 made one in gbcswan's wrt_vsame, on
the way of every byte of a palette (patch 512).

    gbrelax.py build/gbcswan.elf drc_stubs drc_stubs_end
    gbrelax.py build/cvswan.elf sg_line_entry psg_run

Prints how many there are between the two symbols and each one's place,
as the label before it and the offset from it. To run after a change of
gb_drc_asm.s or drc_asm.s: a place that was not in the list before the
change is one the change made (a label of the list may have moved: the
count tells)."""
import sys, bisect
from elftools.elf.elffile import ELFFile
from capstone import Cs, CS_ARCH_X86, CS_MODE_16

elf, lo_name, hi_name = sys.argv[1], sys.argv[2], sys.argv[3]
f = ELFFile(open(elf, 'rb'))
syms = {}
for y in f.get_section_by_name('.symtab').iter_symbols():
    if y.name: syms.setdefault(y.name, y['st_value'] & 0xFFFFF)
lo, hi = syms[lo_name], syms[hi_name]
mem = bytearray(0x110000)
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        a = s['sh_addr'] & 0xFFFFF; mem[a:a + s['sh_size']] = s.data()
labs = sorted((a, n) for n, a in syms.items() if lo <= a < hi and not n.endswith(('!', '&')))
md = Cs(CS_ARCH_X86, CS_MODE_16)
out = []
a = lo
while a < hi:
    ins = next(md.disasm(bytes(mem[a:a + 16]), a), None)
    if ins is None: a += 1; continue
    b = mem[a:a + 3]
    # (a short conditional jump over the 3 bytes of a jmp near)
    if 0x70 <= b[0] <= 0x7F and b[1] == 3 and b[2] == 0xE9:
        i = bisect.bisect_right(labs, (a, '~')) - 1
        out.append('%s+%X' % (labs[i][1], a - labs[i][0]))
    a += ins.size
print('%d conditional jumps made long: %s' % (len(out), ' '.join(out)))
