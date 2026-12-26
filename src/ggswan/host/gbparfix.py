#!/usr/bin/env python3
"""gbparfix.py elf src_dir land... [--apply] - AT_EVEN and AT_ODD put where gbpar.py says (patch 544: gbswan).

    gbparfix.py build/gbswan.elf src/ggswan/gb/ws land_a.txt [land_b.txt ...] [--apply]

elf: the build the GBRUN_LAND files are of; src_dir: where its gb_drc_asm.s and gb_asm.s are, unchanged since
that build. The stretches are gbpar.py's (the code after a jmp or a ret, which nothing falls into); one whose
landings at even and at odd addresses differ by 2 a frame or more is to start at the parity that puts the most
of them at even addresses (the routines': counted from drc_stubs). The source line of a stretch's first
instruction is taken from the assembler's listing of the two files, made here; a stretch that begins inside a
macro's lines is left (said so: POS_TO_LINE has its own mark). Without --apply the list only; with it the
marks are written into the two files, before the labels of the stretch's first instruction - AT_EVEN for an
even address, AT_ODD for an odd one, which each file's two macros give. Build, run again, look with gbpar.py."""
import sys, os, re, bisect, collections, subprocess, tempfile
from elftools.elf.elffile import ELFFile
from capstone import Cs, CS_ARCH_X86, CS_MODE_16
G = '/opt/wonderful/toolchain/gcc-ia16-elf/bin/'
args = [a for a in sys.argv[1:] if a != '--apply']; APPLY = '--apply' in sys.argv
elf, src = args[0], args[1]; lands = args[2:]
f = ELFFile(open(elf, 'rb'))
syms, sizes = {}, {}
for y in f.get_section_by_name('.symtab').iter_symbols():
    if not y.name or y.name.endswith(('!', '&')) or y.name.startswith(('.', '$')): continue
    a = y['st_value'] & 0xFFFFF
    syms.setdefault(y.name, a)
    if y['st_info']['type'] == 'STT_FUNC' and y['st_size']: sizes[y.name] = y['st_size']
mem = bytearray(0x110000); text = []
for s in f.iter_sections():
    if s['sh_flags'] & 2 and s['sh_size'] and s['sh_type'] == 'SHT_PROGBITS':
        a = s['sh_addr'] & 0xFFFFF; mem[a:a + s['sh_size']] = s.data()
        if s['sh_flags'] & 4: text.append((a, a + s['sh_size']))
S0, S1 = syms['drc_stubs'], syms['drc_stubs_end']
md = Cs(CS_ARCH_X86, CS_MODE_16)
land = collections.Counter(); files = 0
for fn in lands:
    frames = 1
    for l in open(fn):
        p = l.split()
        if p[0] == 'frames': frames = int(p[1]); files += 1
        elif p[0] == 'R': land[S0 + int(p[1], 16)] += int(p[2]) / frames
        elif p[0] == 'F': land[int(p[1], 16)] += int(p[2]) / frames
for a in land: land[a] /= max(1, files)
END = ('jmp', 'ljmp', 'ret', 'retf', 'lret', 'iret', 'hlt')
def cuts(a0, a1):
    out = []; prev = None; a = a0; end = False
    for ins in md.disasm(bytes(mem[a0:a1]), a0):
        a = ins.address + ins.size
        if end and ins.mnemonic == 'nop': continue
        if end: out.append(ins.address)
        over = prev is not None and prev.mnemonic[0] == 'j' and prev.mnemonic != 'jmp' and prev.op_str.startswith('0x') and int(prev.op_str, 16) == a
        end = ins.mnemonic in END and not over
        prev = ins
    if a != a1: return out, True
    return out, end
labs = sorted((a, n) for n, a in syms.items() if any(lo <= a < hi for lo, hi in text))
cfun = sorted((syms[n], syms[n] + z, n) for n, z in sizes.items())
def in_c(a):
    i = bisect.bisect_right(cfun, (a, 0x7FFFFFFF, '')) - 1
    return cfun[i] if i >= 0 and cfun[i][0] <= a < cfun[i][1] else None
units = []; addrs = sorted(set(a for a, n in labs)); names = {}
for a, n in labs: names.setdefault(a, n)
cur = None
for i, a in enumerate(addrs):
    nxt = addrs[i + 1] if i + 1 < len(addrs) else a + 1
    c = in_c(a)
    if c:
        if cur and cur[2] == c[2]: continue
        if cur: units.append(cur)
        cur = [c[0], c[1], c[2], 'C']
        continue
    if cur and cur[3] == 'C' and a >= cur[1]:
        units.append(cur); cur = None
    if cur is None or (i and cuts(addrs[i - 1], a)[1]):
        if cur: units.append(cur)
        cur = [a, nxt, names[a], 'A']
    cur[1] = max(cur[1], nxt)
    for e in cuts(a, nxt)[0]:
        cur[1] = e
        units.append(cur)
        cur = [e, nxt, '%s+%X' % (names[a], e - a), 'A']
if cur: units.append(cur)
starts = [u[0] for u in units]; per = {}
for a, v in land.items():
    i = bisect.bisect_right(starts, a) - 1
    if i < 0 or not (units[i][0] <= a < units[i][1]): continue
    e = per.setdefault(i, [0.0, 0.0])
    e[((a - S0) & 1) if S0 <= a < S1 else (a & 1)] += v

# the assembler's listing: for a label and an offset from it, the source line of the instruction there
def listing(name):
    lst = os.path.join(tempfile.gettempdir(), 'parfix_%s.lst' % name)
    cmd = [G + 'ia16-elf-gcc', '-x', 'assembler-with-cpp', '-DLIBWS_USE_EXTBANK', '-DGGSWAN_GB', '-DGB_FAST', '-DGB_WS', '-D__WONDERFUL__',
           '-D__WONDERFUL_WSWAN__', '-march=v30mz', '-mtune=v30mz', '-mregparmcall', '-ffreestanding', '-mcmodel=medium', '-msegelf',
           '-mcs-jump-tables', '-I' + src, '-I' + os.path.join(src, '../core'), '-isystem', '/opt/wonderful/target/wswan/medium/include',
           '-isystem', os.path.join(src, '../../../../vendor/libnile/dist/wswan/medium/include'), '-Wa,-alhn=' + lst, '-c', '-o', lst + '.o', os.path.join(src, name + '.s')]
    subprocess.run(cmd, check=True)
    ent = []; lab = {}
    for l in open(lst, errors='replace'):
        m = re.match(r'^\s*(\d+)\s+([0-9a-f]{4})\s+[0-9A-F]+\s*\t(.*)$', l)
        if m: ent.append((int(m.group(1)), int(m.group(2), 16), m.group(3))); continue
        m = re.match(r'^\s*(\d+)\s+\t\s*([.\w$]+):', l)
        if m: lab.setdefault(m.group(2), len(ent))
    return ent, lab
out = []
for name, lo, hi in (('gb_drc_asm', S0, S1), ('gb_asm', None, None)):
    ent, lab = listing(name)
    if lo is None and 'gb_line_entry' in lab: print('gb_asm.s: offset 0 of its code is at an %s address (gb_line_entry %05X, offset %04X)' % ('odd' if (syms['gb_line_entry'] - ent[lab['gb_line_entry']][1]) & 1 else 'even', syms['gb_line_entry'], ent[lab['gb_line_entry']][1]))
    for i, (ev, od) in per.items():
        u = units[i]
        if u[3] != 'A' or abs(od - ev) < 2: continue
        if (lo is not None) != (S0 <= u[0] < S1): continue
        nm, _, off = u[2].partition('+'); off = int(off, 16) if off else 0
        if nm not in lab: continue                      # (the other file's)
        k = lab[nm]
        if k >= len(ent): continue
        want_off = ent[k][1] + off
        while k < len(ent) and ent[k][1] != want_off:
            if ent[k][1] > want_off + 0x400 or ent[k][1] < ent[lab[nm]][1]: k = len(ent)
            else: k += 1
        if k >= len(ent): print('?? no line for', u[2]); continue
        ln = ent[k][0]
        if k and ent[k - 1][0] == ln:
            print('   (in a macro: left) %-28s even %6.1f odd %6.1f' % (u[2], ev, od)); continue
        par_now = ((u[0] - S0) & 1) if lo is not None else (u[0] & 1)
        want = par_now if ev >= od else par_now ^ 1         # the start's parity that puts the most landings at even addresses
        out.append((name, ln, 'AT_ODD' if want else 'AT_EVEN', u[2], ev, od, par_now))
gain = sum(max(0, od - ev) for _, _, _, _, ev, od, _ in out)
print('%d stretches to pin; %.1f fewer odd landings a frame' % (len(out), gain))
for name, ln, mac, un, ev, od, pn in sorted(out):
    print('  %-10s line %5d %-7s %-28s even %6.1f odd %6.1f%s' % (name, ln, mac, un, ev, od, '' if (mac == 'AT_ODD') == bool(pn) else '  (moves)'))
if APPLY:
    for name in ('gb_drc_asm', 'gb_asm'):
        p = os.path.join(src, name + '.s'); L = open(p, newline='').read().split('\n')
        for _, ln, mac, un, ev, od, pn in sorted((o for o in out if o[0] == name), key=lambda o: -o[1]):
            i = ln - 1                                  # (0-based index of the first instruction's line)
            while i > 0 and re.match(r'^\s*(\.global\s+\S+|[.\w$]+:)\s*(//.*)?$', L[i - 1]): i -= 1
            if re.match(r'^\s*AT_(EVEN|ODD)\s*$', L[i - 1]): L[i - 1] = '    ' + mac
            else: L.insert(i, '    ' + mac)
        open(p, 'w', newline='').write('\n'.join(L))
    print('applied')
