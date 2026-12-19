#!/usr/bin/env python3
"""
gb_scan: a Game Boy game's code found without playing it, written as the
blocks of a gbswan .dyn file (for the plugin, which translates them at the
start, and for tools/gb2wsc.py, which puts them in a .wsc).

    tools/gb_scan.py game.gb -o game.dyn [--dyn played.dyn ...]
        [--elf build/gbswan.elf --frames 3000]

Three ways, their blocks in this order in the file (the plugin translates
them in it until its room for translated code is nearly full - about 2,200
blocks - so the likelier first):
1. the .dyn files given (blocks the plugin translated while the game was
   played);
2. --elf: the game run in the simulator (src/ggswan/host/gbrun.py) by that
   plugin build for --frames Game Boy frames, its keys pressed by a fixed
   pattern (START, A, the pad, B...): the blocks the plugin translated
   then, from the .dyn it writes;
3. a static walk of the ROM from its start (0100h) and its interrupts'
   addresses (40h-60h), following jumps, calls, RSTs and returns'
   addresses, both ways of a conditional jump, and the ROM bank a
   constant written to 2000h-3FFFh selects (LD A, n / LD (nn), A,
   LD (HL), n with HL known). A jump into 4000h-7FFFh with no bank known
   is taken in the bank of the code making it (or not at all, from bank
   0). It stops at an instruction the Game Boy does not have, at JP (HL)
   and at what reads as data. Blocks start where the plugin's would: at
   the targets of jumps and calls, after calls and RSTs, after
   conditional jumps.

Each block is the 4 bytes of a .dyn entry: its address and its key (the
ROM bank + 1: bank 0's for 0000h-3FFFh).
"""
import argparse, os, re, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
GBRUN = os.path.join(HERE, '..', 'src', 'ggswan', 'host', 'gbrun.py')

# the SM83's instructions' lengths (CB xx: 2)
LEN = [1] * 256
for o in (0x06, 0x0E, 0x16, 0x1E, 0x26, 0x2E, 0x36, 0x3E, 0x18, 0x20, 0x28, 0x30, 0x38,
          0xC6, 0xCE, 0xD6, 0xDE, 0xE6, 0xEE, 0xF6, 0xFE, 0xE0, 0xF0, 0xE8, 0xF8, 0xCB, 0x10):
    LEN[o] = 2
for o in (0x01, 0x11, 0x21, 0x31, 0x08, 0xC2, 0xC3, 0xCA, 0xD2, 0xDA, 0xC4, 0xCC, 0xCD, 0xD4, 0xDC,
          0xEA, 0xFA):
    LEN[o] = 3
ILLEGAL = {0xD3, 0xDB, 0xDD, 0xE3, 0xE4, 0xEB, 0xEC, 0xED, 0xF4, 0xFC, 0xFD}

class Rom:
    def __init__(self, data):
        self.d = data
        self.banks = max(2, (len(data) + 0x3FFF) >> 14)
    def at(self, bank, pc):
        """the byte at pc with that bank at 4000h, or None outside the ROM"""
        if pc < 0x4000: a = pc
        elif pc < 0x8000: a = bank * 0x4000 + pc - 0x4000
        else: return None
        return self.d[a] if a < len(self.d) else None

def switcher(rom, t):
    """does the routine at t (bank 0) write A to 2000h-3FFFh before its
    first RET (a routine that selects the bank A says)?"""
    hl = None
    for _ in range(16):
        op = rom.at(0, t)
        if op is None or op in ILLEGAL or t >= 0x4000: return False
        n = LEN[op]
        nn = (rom.at(0, t + 1) or 0) | (rom.at(0, t + 2) or 0) << 8
        if op == 0xEA and 0x2000 <= nn < 0x4000: return True
        if op == 0x21: hl = nn
        if op == 0x77 and hl is not None and 0x2000 <= hl < 0x4000: return True
        if op in (0xC9, 0xD9, 0xC3, 0x18, 0xE9) or (op & 0xC7) == 0xC7: return False
        t += n
    return False

def walk(rom, roots, ends):
    """the static walk: block starts as (pc, bank) (bank 0 for 0000h-3FFFh);
    ends gets the addresses just after an unconditional end (RET, JP, JR)"""
    starts, seen, todo = [], set(), list(roots)
    def add(pc, bank, start=True):
        if pc >= 0x8000: return
        b = 0 if pc < 0x4000 else bank
        if b <= 0 and pc >= 0x4000: return
        if b >= rom.banks: return
        if start and (pc, b) not in seen:
            seen.add((pc, b)); starts.append((pc, b)); todo.append((pc, b))
    for pc, b in roots:
        seen.add((pc, b)); starts.append((pc, b))
    rst_used = set()
    while todo:
        pc, bank = todo.pop(0)
        a = None; hl = None             # (what A and HL are known to be in this run)
        cur = bank                      # (the bank at 4000h as this code goes)
        for _ in range(4096):
            op = rom.at(bank, pc)
            if op is None or op in ILLEGAL: break
            n = LEN[op]
            b1 = rom.at(bank, pc + 1) if n > 1 else 0
            b2 = rom.at(bank, pc + 2) if n > 2 else 0
            if b1 is None or b2 is None: break
            nn = b1 | b2 << 8
            nxt = pc + n
            # the bank a constant selects
            if op == 0x3E: a = b1
            elif op == 0xAF: a = 0
            elif op == 0x21: hl = nn
            elif op == 0xEA and 0x2000 <= nn < 0x4000 and a is not None: cur = max(1, a & 0x7F) if a else 1
            elif op == 0x77 and hl is not None and 0x2000 <= hl < 0x4000 and a is not None: cur = max(1, a & 0x7F)
            elif op == 0x36 and hl is not None and 0x2000 <= hl < 0x4000: cur = max(1, b1 & 0x7F)
            else:
                # (anything else that writes A or HL: no longer known)
                if op in (0x3C, 0x3D, 0x0A, 0x1A, 0x2A, 0x3A, 0x7E, 0xF0, 0xFA, 0xF2, 0xF1, 0x1F, 0x17, 0x0F, 0x07, 0x2F, 0x27) \
                        or 0x78 <= op <= 0x7F or 0x80 <= op <= 0xBF and op < 0xB8 or op in (0xC6, 0xCE, 0xD6, 0xDE, 0xE6, 0xEE, 0xF6):
                    a = None
                if op in (0x22, 0x2A, 0x32, 0x3A, 0x23, 0x2B, 0x29, 0x09, 0x19, 0x39, 0xE1, 0xF8, 0x2C, 0x2D, 0x24, 0x25, 0x2E, 0x26) \
                        or 0x60 <= op <= 0x6F:
                    hl = None
                if op == 0xCB: a = None if (b1 & 7) == 7 else a
            if op in (0xC3, 0xCD, 0xC2, 0xCA, 0xD2, 0xDA, 0xC4, 0xCC, 0xD4, 0xDC):
                tgt_bank = bank if nn >= 0x4000 and pc >= 0x4000 and cur == bank else cur
                if nn >= 0x4000 and pc < 0x4000 and cur == 0: tgt_bank = -1
                add(nn, tgt_bank)
                if op == 0xC3:
                    ends.add((nxt, bank))
                    break
                add(nxt, bank)          # (after a call or a conditional jump: a block's start)
                if op in (0xCD, 0xC4, 0xCC, 0xD4, 0xDC):
                    # (a call to a routine that selects the bank in A)
                    if nn < 0x4000 and a is not None and switcher(rom, nn): cur = max(1, a & 0x7F)
                    a = hl = None
            elif op in (0x18, 0x20, 0x28, 0x30, 0x38):
                t = (nxt + (b1 - 256 if b1 > 127 else b1)) & 0xFFFF
                add(t, bank)
                if op == 0x18:
                    ends.add((nxt, bank))
                    break
                add(nxt, bank)
            elif (op & 0xC7) == 0xC7:   # RST
                rst_used.add(op & 0x38)
                add(op & 0x38, 0)
                add(nxt, bank)
                a = hl = None
            elif op in (0xC9, 0xD9, 0xE9):  # RET, RETI, JP (HL)
                ends.add((nxt, bank))
                break
            elif op in (0xC0, 0xC8, 0xD0, 0xD8):  # RET cc
                add(nxt, bank)
            elif op == 0x76 or op == 0x10:      # HALT, STOP
                add(nxt, bank)
            elif op == 0xFB:                    # EI: the block ends after the next instruction
                o2 = rom.at(bank, nxt)
                if o2 is not None and o2 not in ILLEGAL: add(nxt + LEN[o2], bank)
            pc = nxt
            if pc >= 0x8000 or (pc == 0x4000 and bank == 0): break
    return starts

def read_dyn(path):
    b = open(path, 'rb').read()
    if b[:3] != b'GDY':
        sys.exit('%s: not a .dyn' % path)
    return [b[i:i + 4] for i in range(4, len(b) - 3, 4)]

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('rom')
    ap.add_argument('-o', '--out', required=True)
    ap.add_argument('--dyn', action='append', default=[])
    ap.add_argument('--elf')
    ap.add_argument('--frames', type=int, default=3000)
    ap.add_argument('--no-static', action='store_true')
    ap.add_argument('--tiers', type=int, default=1, help='the static walk\'s tiers kept: 0 the walk, 1 with pointers after code, 2 with the raw ROM')
    ap.add_argument('--max', type=int, default=1600, help='blocks at most in the file (0: all)')
    a = ap.parse_args()
    rom = Rom(open(a.rom, 'rb').read())

    out, have = [], set()
    def put(e, src):
        if e[2:4] == b'\0\0' or e in have: return 0
        have.add(e); out.append(e); return 1
    counts = {}
    for d in a.dyn:
        counts['played'] = counts.get('played', 0) + sum(put(e, 'p') for e in read_dyn(d))
    if a.elf:
        tmp = tempfile.mkdtemp(prefix='gbscan')
        dyn = os.path.join(tmp, 'run.dyn')
        open(dyn, 'wb').write(b'GDY1')
        # the keys: START now and then, A and B, the pad's four ways
        keys, f, pat = [], 120, [0x200, 0, 0x400, 0, 0x010, 0x040, 0x400, 0, 0x020, 0x080, 0x800, 0, 0x400, 0x010, 0x020]
        i = 0
        while f < a.frames:
            keys.append('%d:%X' % (f, pat[i % len(pat)])); f += 23 + (i * 7) % 31; i += 1
        env = {k: v for k, v in os.environ.items() if not k.startswith('GBRUN_')}
        env.update(GBRUN_GBTIME='1', GBRUN_DYNFILE=dyn, GBRUN_SHOTS='', GBRUN_STREQ=str(a.frames - 2),
                   GBRUN_STFILE=os.path.join(tmp, 'run.st0'))
        r = subprocess.run([sys.executable, GBRUN, a.elf, a.rom, str(a.frames), os.path.join(tmp, 'shot'), ','.join(keys)],
                           env=env, capture_output=True, text=True)
        if r.returncode:
            sys.exit('the simulator failed:\n' + (r.stdout + r.stderr)[-2000:])
        counts['run'] = sum(put(e, 'r') for e in read_dyn(dyn))
        # (gbcswan: how the game ran - most of its frames at double speed,
        # the work RAM's banks mapped, the stack in them: the first entry,
        # FFFFh, FB00h + 8, 4 and 16, for tools/gb2wsc.py; the plugin
        # passes over it)
        m = re.search(r'Color: double speed in (\d+) of (\d+) Game Boy frames, work RAM banks (\w+), stack at D000h-DFFFh in (\d+)', r.stdout)
        if m:
            seen = (8 if int(m.group(1)) * 2 > int(m.group(2)) else 0) | (4 if m.group(3) == 'mapped' else 0)
            if (seen & 4) and int(m.group(4)) * 2 > int(m.group(2)): seen |= 16
            if seen: out.insert(0, struct.pack('<HH', 0xFFFF, 0xFB00 | seen))
    if not a.no_static:
        roots = [(0x100, 0)] + [(v, 0) for v in (0x40, 0x48, 0x50, 0x58, 0x60)]
        # (a function reached only through a pointer - a table of them, an
        # address loaded and jumped to: one that begins just after the end
        # of code already found, whose address is a word somewhere in its
        # bank or in bank 0, is walked too, until nothing new comes)
        words = {}
        d = rom.d
        for i in range(0, len(d) - 1):
            words.setdefault(d[i] | d[i + 1] << 8, set()).add(i >> 14)
        found = []
        raw_done = False
        tier = {}                       # (each start's tier: 0 the walk, 1 pointers after code, 2 the raw ROM)
        stage = 0
        while True:
            ends = set()
            found = walk(rom, roots, ends)
            for x in found: tier.setdefault(x, stage)
            fs, rs = set(found), set(roots)
            # (bank 0's code is always there: a word anywhere may point at it)
            new = [(pc, b) for pc, b in ends if pc < 0x8000 and (pc, b) not in fs and (pc, b) not in rs
                   and (words.get(pc) if pc < 0x4000 else words.get(pc, set()) & {0, b})]
            if new: stage = max(stage, 1)
            if not new and not raw_done:
                # (then the ROM as it is: every address just after a RET,
                # RETI, JP nn or JR whose address is a word somewhere, and
                # whose first instructions are the Game Boy's)
                raw_done = True
                stage = 2
                for i in range(0, len(d) - 3):
                    o = d[i]
                    j = i + (1 if o in (0xC9, 0xD9) else 3 if o == 0xC3 else 2 if o == 0x18 else 0)
                    if j == i or (j >> 14) != (i >> 14): continue
                    b = j >> 14
                    pc = j if b == 0 else 0x4000 + (j & 0x3FFF)
                    if (pc, b) in fs or (pc, b) in rs: continue
                    if not (words.get(pc) if b == 0 else words.get(pc, set()) & {0, b}): continue
                    k, ok = pc, True
                    for _ in range(4):
                        q = rom.at(b, k)
                        if q is None or q in ILLEGAL or q == 0xFF: ok = False; break
                        k += LEN[q]
                    if ok: new.append((pc, b))
            if not new: break
            roots += new
        n = 0
        # (by tier, then bank 0 first, then the others: the likelier first)
        for pc, b in sorted(found, key=lambda x: (tier[x], x[0] >= 0x4000, x[1], x[0])):
            if tier[(pc, b)] > a.tiers or (a.max and len(out) >= a.max): continue
            n += put(struct.pack('<HH', pc, (b if pc >= 0x4000 else 0) + 1), 's')
        counts['static'] = n
    open(a.out, 'wb').write(b'GDY1' + b''.join(out))
    print('%s: %d blocks (%s)' % (a.out, len(out), ', '.join('%s %d' % kv for kv in counts.items())))

if __name__ == '__main__':
    main()
