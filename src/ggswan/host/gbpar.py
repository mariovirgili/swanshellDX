#!/usr/bin/env python3
"""gbpar.py - the parity of the places jumps land on, in a plugin's
assembly. A jump, a call or a return to an odd address takes the
WonderSwan's CPU a cycle more than one to an even address (the first
fetch brings one byte of code for two). A stretch of code that nothing
falls into - it starts after a jmp or a ret - can start at an even or an
odd address for the price of a byte never run before it, and what lands
inside it then changes parity together (gbcswan's gb_drc_asm.s and
gb_asm.s: AT_EVEN or AT_ODD before it).

    GBRUN_LAND=land_a.txt GBRUN_HW=1 GBRUN_GBTIME=1 GBRUN_PROF_FROM=n \
        gbrun.py build/gbcswan.elf rom.gbc frames out "keys"
    gbpar.py build/gbcswan.elf land_a.txt [land_b.txt ...]

The land files are gbrun.py's GBRUN_LAND=file, of the same build: every
place a jump landed on outside the translated code, with how often (R:
the routines copied to each bank of code, by offset; F: the plugin's own
code, by address; T: the translated code's even and odd landings, summed).
Or wsrun.py's WSRUN_LAND=file, with a Z80 plugin's elf (patch 519: its
assembly is ws/drc_asm.s; the routines at the start of each bank of code
are made as the plugin starts and are not in the elf, so R is summed by
parity and the odd places most landed on are listed; B: the translated
blocks' starts).
For each stretch: where it starts, what lands in it at even and at odd
addresses a frame (the mean of the files), the places most landed on,
and what the other parity would save. The stretches are cut after every
jmp and ret (a stretch that starts at no label is named by the label
before it and the offset from it), but not after the jmp of a
conditional jump the assembler made long - gbrelax.py - which is one
instruction of the source. The C functions are one stretch each: their
code is the compiler's, only where they start can change
(-falign-functions=2 has them at even addresses)."""
import sys, bisect, collections
from elftools.elf.elffile import ELFFile
from capstone import Cs, CS_ARCH_X86, CS_MODE_16

f = ELFFile(open(sys.argv[1], 'rb'))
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
S0, S1 = syms.get('drc_stubs', 0), syms.get('drc_stubs_end', 0)     # (a Z80 plugin has none)
md = Cs(CS_ARCH_X86, CS_MODE_16)

# the landings a frame, the mean of the files: by address (the routines': their address in the elf)
land = collections.Counter(); files = 0; tr = [0.0, 0.0]; bl = [0.0, 0.0]; rt = collections.Counter()
for fn in sys.argv[2:]:
    frames = 1
    for l in open(fn):
        p = l.split()
        if p[0] == 'frames': frames = int(p[1]); files += 1
        elif p[0] == 'R' and S1: land[S0 + int(p[1], 16)] += int(p[2]) / frames
        elif p[0] == 'R': rt[int(p[1], 16)] += int(p[2]) / frames
        elif p[0] == 'F': land[int(p[1], 16)] += int(p[2]) / frames
        elif p[0] == 'T': tr[int(p[1]) & 1] += int(p[2]) / frames
        elif p[0] == 'B': bl[int(p[1]) & 1] += int(p[2]) / frames
for a in land: land[a] /= max(1, files)

END = ('jmp', 'ljmp', 'ret', 'retf', 'lret', 'iret', 'hlt')
def cuts(a0, a1):
    # the code from a0 to a1: the addresses after an instruction nothing goes on from (the bytes never run that
    # pad what follows passed over), and whether it ends with one. Not after a jmp that a conditional jump just
    # before it jumps over - a conditional jump the assembler made long, or written as its two: what follows is
    # where that one lands, and cannot be moved without it
    out = []; prev = None; a = a0; end = False
    for ins in md.disasm(bytes(mem[a0:a1]), a0):
        a = ins.address + ins.size
        if end and ins.mnemonic == 'nop': continue
        if end: out.append(ins.address)
        over = prev is not None and prev.mnemonic[0] == 'j' and prev.mnemonic != 'jmp' and prev.op_str.startswith('0x') and int(prev.op_str, 16) == a
        end = ins.mnemonic in END and not over
        prev = ins
    if a != a1: return out, True                # (data, or not code to the end: nothing runs into what follows)
    return out, end

# the labels, in order, of the code that is assembly: the routines, and the plugin's text outside the C functions
labs = sorted((a, n) for n, a in syms.items() if any(lo <= a < hi for lo, hi in text))
cfun = sorted((syms[n], syms[n] + z, n) for n, z in sizes.items())
def in_c(a):
    i = bisect.bisect_right(cfun, (a, 0x7FFFFFFF, '')) - 1
    return cfun[i] if i >= 0 and cfun[i][0] <= a < cfun[i][1] else None
units = []      # (start, end, name)
addrs = sorted(set(a for a, n in labs))
names = {}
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
starts = [u[0] for u in units]
tot = collections.Counter(); per = {}
for a, v in land.items():
    i = bisect.bisect_right(starts, a) - 1
    if i < 0 or not (units[i][0] <= a < units[i][1]): continue
    e = per.setdefault(i, [0.0, 0.0, []])
    # (the routines run at their offset from drc_stubs, which is even in each bank; the rest at their address)
    odd = ((a - S0) & 1) if S0 <= a < S1 else (a & 1)
    e[odd] += v; e[2].append((v, a))
rows = []
for i, (ev, od, lst) in per.items():
    u = units[i]
    kind = ('routines' if S0 <= u[0] < S1 else 'assembly') if u[3] == 'A' else 'C'
    tot[kind, 'even'] += ev; tot[kind, 'odd'] += od; tot[kind, 'gain'] += max(0, od - ev)
    rows.append((od - ev, kind, u, ev, od, lst))
rows.sort(key=lambda r: -r[0])
print('landings a frame (mean of %d files), by kind of code:' % files)
for k in ('routines', 'assembly', 'C'):
    print('   %-9s even %8.1f  odd %8.1f  - each stretch at its better parity: %7.1f fewer odd' % (k, tot[k, 'even'], tot[k, 'odd'], tot[k, 'gain']))
if tr[0] or tr[1]: print('   (the translated code: even %.1f, odd %.1f)' % (tr[0] / max(1, files), tr[1] / max(1, files)))
if bl[0] or bl[1]: print('   (the translated blocks\' starts: even %.1f, odd %.1f)' % (bl[0] / max(1, files), bl[1] / max(1, files)))
if rt:
    n = max(1, files)
    print('   (the routines of each bank of code: even %.1f, odd %.1f; the odd places: %s)' % (sum(v for a, v in rt.items() if not a & 1) / n, sum(v for a, v in rt.items() if a & 1) / n,
          ' '.join('%04X:%.0f' % (a, v / n) for a, v in sorted(rt.items(), key=lambda kv: -kv[1]) if a & 1 and v / n >= 1)[:400]))
print('stretches whose other parity is better (odd - even landings a frame), then the rest:')
for g, kind, u, ev, od, lst in rows:
    if abs(g) < 0.5 and ev + od < 2: continue
    off = ('+%04X' % (u[0] - S0)) if S0 <= u[0] < S1 else '%05X' % u[0]
    top = ' '.join('%s%s:%.0f' % (names.get(a, '%s+%X' % (u[2], a - u[0])) if a in names else '+%X' % (a - u[0]), '' if not ((a - S0) & 1 if S0 <= a < S1 else a & 1) else '(odd)', v) for v, a in sorted(lst, reverse=True)[:5])
    print('   %+8.1f  %-8s %-26s %s  even %7.1f odd %7.1f   %s' % (g, kind, u[2][:26], off, ev, od, top[:110]))
