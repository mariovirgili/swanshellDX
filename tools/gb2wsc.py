#!/usr/bin/env python3
"""
GB2WSC: a Game Boy game as a .wsc of its own, translated for the WonderSwan
before it runs by the gbswan plugin it carries (SwanShellDX, nileswan).
src/ggswan/GB-AOT.md (milestone 1).

    tools/gb2wsc.py --elf build/gbswan.elf --plugin dist/NILESWAN/PLUG_GB.BIN \
        --rom game.gb --dyn run.dyn [--dyn static.dyn ...] -o game.wsc

The blocks: the .dyn files' (tools/gbdyn's run of the game first, then
tools/gb_scan.py's static walk - "--tiers 2 --max 0" - then played ones),
once each, in their order, written as a "GDYA" list. The plugin's .elf is
run in the simulator (src/ggswan/host/gbrun.py) on the game and translates
the whole list (gb_main.c, dyn_read: drc_aot 2 - no flush, nothing taken
for sure of the cartridge's RAM) into the code's first seven segments; a
state is kept before the game's first instruction, and the PSRAM's banks
of that state and of the translation (the linear area's segments
4000h-D000h, banks 74h-7Dh in the simulator) are taken as it was kept.
In the image (drc_aot 1) nothing in the ROM is translated again: a block
the list did not have is the interpreter's; code the game runs from its
RAM is translated in the eighth segment while there is room. A newer
plugin: run this again with it. The .elf and the .BIN must be of the
same build (the state is the plugin's own memory).

The .wsc (its size a power of two, loaded by the menu's bootstub from
PSRAM bank 0):
    bank 0             the game's ROM (where the plugin's load_rom puts it)
    after it           the banks 74h-7Dh as the simulator left them
                       (the translation's table and code, the state)
    the third last     "GB2WSC1", the state's head (16 bytes), the game's
                       size (4), the sections' count, then each section:
                       its first bank in the image, its linear segment
                       (4-Dh), banks
    the end            PLUG_GB.BIN with its aot_tag set (":on"), its
                       footer made this image's (size, the game's battery
                       RAM as 32 KiB of SRAM, checksum)
gb_main.c (aot_find, aot_copy, state_load_x) starts it.
"""
import argparse, os, re, shutil, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
GBRUN = os.path.join(HERE, '..', 'src', 'ggswan', 'host', 'gbrun.py')
ROM_SIZES = [2, 4, 8, 16, 32, 48, 64, 96, 128, 256, 512, 1024]     # (the footer's codes: 64 KiB banks)
LIN_FIRST, LIN_BANKS = 0x74, 10          # PSRAM banks 74h-7Dh: the linear area's segments 4000h-D000h in the simulator
HOME = 7                                 # (the plugin's own region: port C0h 7, banks 70h-7Fh)
TAG_OFF, TAG_ON = b'GB2WSC1-TAG:off', b'GB2WSC1-TAG:on\0'
# gbcswan (the Color's plugin, patch 468): the state it keeps is in PSRAM
# banks of its own, outside the linear area - the internal RAM in 40h, the
# work RAM's banks 1-7 in 43h (gb_map.h: GB_ST_BANK, GB_ST_BANK3) - and
# they go into the image as sections of their own, copied back at the start
EXTRA = []

def build_date(data):
    m = re.search(rb'[A-Z][a-z]{2} [ \d]\d \d{4}\d\d:\d\d:\d\d', data)
    return m.group(0) if m else None

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--plugin', required=True)
    ap.add_argument('--rom', required=True)
    ap.add_argument('--dyn', action='append', default=[])
    ap.add_argument('-o', '--out', required=True)
    ap.add_argument('--keep', help='a folder to keep the simulator\'s files in (in a new folder inside it)')
    ap.add_argument('--fill', type=float, default=0.85, help='how full a region is packed, by the blocks\' estimated size')
    ap.add_argument('--regions', type=int, default=0, help='regions at least (a test: 2 splits even a small game)')
    ap.add_argument('--core', type=int, help='the blocks, of those given, the first area\'s segments are counted for (default: all)')
    ap.add_argument('--hints', type=int, default=0, choices=(0, 1, 2, 3), help='1: the stack is in the cartridge\'s RAM, 2: the cartridge\'s RAM through pointers all the time (GB2WSC.exe sees both in its run)')
    ap.add_argument('--wmap', type=int, default=0, choices=(0, 1), help='gbcswan: 1 the work RAM\'s banks mapped (as a "GDYM" .dyn among those given says by itself)')
    ap.add_argument('--double', type=int, default=0, choices=(0, 1), help='gbcswan: 1 the image built for the Color\'s double speed (as a list of tools/gb_scan.py --elf says by itself)')
    ap.add_argument('--spmap', type=int, default=0, choices=(0, 1), help='gbcswan: 1 the stack in the work RAM\'s mapped banks, D000h-DFFFh (as a list of tools/gb_scan.py --elf says by itself)')
    ap.add_argument('--ro', type=int, default=0, choices=(0, 1), help='1: no exit keeps where it went first either (a test: code that is never written)')
    a = ap.parse_args()

    plugin = open(a.plugin, 'rb').read()
    elf = open(a.elf, 'rb').read()
    if build_date(plugin) is None or build_date(plugin) != build_date(elf):
        sys.exit('the .elf and the .BIN are not of the same build')
    if len(plugin) > 0x20000:
        sys.exit('the plugin is over 128 KiB')
    if plugin.count(TAG_OFF) != 1:
        sys.exit('no aot_tag in the plugin (a plugin before GB2WSC?)')
    plugin = plugin.replace(TAG_OFF, TAG_ON)
    rom = open(a.rom, 'rb').read()
    gbc = b'gbv_map88\0' in elf
    if gbc: EXTRA[:] = [(0x40, 1), (0x43, 1)]
    mapped = False      # (a played .dyn that says the work RAM's banks were mapped: "GDYM")
    seen_h = 0          # (a list's own FFFFh, FB0nh: what tools/gb_scan.py's run saw, 4 mapped, 8 double speed, 16 the stack in the mapped banks)

    # the .dyn files' blocks, once each, in their order
    seen, blocks = set(), []
    n_first = 0         # (the first file's blocks: the ones that count most)
    for d in a.dyn:
        b = open(d, 'rb').read()
        if b[:4] not in (b'GDY1', b'GDYA') + ((b'GDYM',) if gbc else ()):
            sys.exit('%s: not a gbswan .dyn' % d)
        if b[:4] == b'GDYM': mapped = True
        if (len(b) - 4) % 4:
            sys.exit('%s: cut short' % d)
        for i in range(4, len(b) - 3, 4):
            # (an older GDYA list's markers left out: the plan makes its own)
            if b[i:i + 2] == b'\xff\xff' and b[i + 3] == 0xFB:
                if gbc: seen_h |= b[i + 2] & 0x1C
                continue
            if b[i:i + 2] == b'\xff\xff' and b[i + 3] >= 0xFC: continue
            if b[i:i + 4] not in seen:
                seen.add(b[i:i + 4]); blocks.append(b[i:i + 4])
        if d is a.dyn[0]: n_first = len(blocks)

    # (a folder of its own: inside --keep, never the files already there)
    if a.keep:
        os.makedirs(a.keep, exist_ok=True)
        tmp = tempfile.mkdtemp(prefix='gb2wsc-', dir=a.keep)
    else:
        tmp = tempfile.mkdtemp(prefix='gb2wsc')

    if gbc:
        # (gbcswan's image has one region yet - the frame's lists are in a
        # segment of the linear area the other regions do not have: the
        # blocks that fit the plugin's own seven segments, the first given)
        cap = 7 * (int(SEG_ROOM * a.fill) // BLOCK)
        if len(blocks) > cap:
            print('gbcswan: one region, %d of the %d blocks given (the first)' % (cap, len(blocks)))
            blocks = blocks[:cap]
            n_first = min(n_first, cap)
        if a.regions > 1: sys.exit('gbcswan: one region yet')
    rom_banks = (len(rom) + 0xFFFF) >> 16
    rom0 = [e for e in blocks if struct.unpack('<H', e[:2])[0] < 0x4000]
    banks = {}                          # (the second area's blocks by bank, in the order the banks come)
    for e in blocks:
        pc, key = struct.unpack('<HH', e)
        if pc >= 0x4000: banks.setdefault(key, []).append(e)
    fill = a.fill
    k_min = n0_max = again0 = 0
    for attempt in range(8):
        lst, regs, img_banks, planned, k, n0, core0, cap0 = regions_plan(rom0, banks, rom_banks, fill, a.regions, blocks, n_first, k_min, a.core, n0_max)
        # (FFFFh, FB00h + n: what a run of the game saw of the cartridge's RAM)
        hints = a.hints | (4 if mapped or a.wmap else 0) | (8 if a.double else 0) | (16 if a.spmap else 0) | seen_h
        if hints: lst = [struct.pack('<HH', 0xFFFF, 0xFB00 | hints)] + lst
        dyn = os.path.join(tmp, 'game.dyn')
        # ("GDYA": the builder's list - gb_main.c translates it all, nothing
        # taken for sure of the cartridge's RAM; FFFFh, FE00h + n: the blocks
        # after it go into the region of port C0h n; FFFFh, FC00h: the list
        # again, the second pass - the exits joined. A plugin from before
        # patch 449 has no second pass: the list once)
        two = b'drc_aot_moved\0' in open(a.elf, 'rb').read()
        if a.ro and not two: sys.exit('--ro 1 needs a plugin of patch 449 or later')
        again = struct.pack('<HH', 0xFFFF, 0xFC00 | a.ro) + b''.join(lst) if two else b''
        open(dyn, 'wb').write(b'GDYA' + b''.join(lst) + again)
        for f_ in ('game.st0', 'psram.bin'):
            if os.path.exists(os.path.join(tmp, f_)): os.remove(os.path.join(tmp, f_))
        env = {k: v for k, v in os.environ.items() if not k.startswith('GBRUN_')}
        env.update(GBRUN_GBTIME='1', GBRUN_DYNFILE=dyn, GBRUN_STREQ='0',
                   GBRUN_STFILE=os.path.join(tmp, 'game.st0'), GBRUN_PSDUMP=os.path.join(tmp, 'psram.bin'))
        env['GBRUN_SHOTS'] = ''       # (no pictures: the screen may not be set up yet)
        r = subprocess.run([sys.executable, GBRUN, a.elf, a.rom, '1', os.path.join(tmp, 'shot')],
                           env=env, capture_output=True, text=True)
        open(os.path.join(tmp, 'gbrun.txt'), 'w').write(r.stdout + r.stderr)
        if r.returncode or 'fail: ' in r.stdout or not os.path.exists(env['GBRUN_PSDUMP']):
            sys.exit('the simulator failed: %s' % os.path.join(tmp, 'gbrun.txt'))
        ps = open(env['GBRUN_PSDUMP'], 'rb').read()      # (banks 0-7Fh)
        if len(ps) != 0x800000:
            sys.exit('the PSRAM dump is cut short')
        # (each region's table, bank n4h: 8192 places of pc, key, off, seg;
        # the first area's blocks are in all of them)
        def table(c0):
            t = ps[(c0 * 16 + 4) << 16:(c0 * 16 + 5) << 16]
            return set(t[i:i + 4] for i in range(0, 0x10000, 8) if t[i + 2] | t[i + 3])
        done = set()
        for c0 in [HOME] + [c for c in regs if c != HOME]:
            done |= table(c0)
        lost = len(blocks) - len(done & set(blocks))
        # (not the blocks at 3FFDh-3FFFh: the builder leaves them to the interpreter)
        lost0 = sum(1 for e in rom0[:n0] if e not in done and struct.unpack('<H', e[:2])[0] < 0x3FFD)
        if regs and lost0 and again0 < 3:
            again0 += 1
            # (a segment more for the first area if the blocks left out
            # are the ones that count, else fewer of the raw ROM's)
            if k < 5 and (n0 <= core0 or len(rom0) <= (k + 1) * cap0): k_min = k + 1
            else: n0_max = max(1, n0 - lost0 - 8)
            print('%d blocks of the first area left out: again, %s' % (lost0, '%d segments for it' % k_min if k_min > k else '%d of them given' % n0_max))
            continue
        if not regs or lost <= planned + len(blocks) // 20 or fill <= 0.55:
            break
        fill -= 0.15          # (blocks left out: the regions packed less full)
        print('%d blocks left out: the regions again, %d%% full' % (lost, fill * 100))
    st = open(env['GBRUN_STFILE'], 'rb').read()
    if st[:4] != b'GBST':
        sys.exit('no state was kept: %s' % os.path.join(tmp, 'gbrun.txt'))
    head = st[:16]

    n = img_banks
    img = bytearray(b'\xFF' * (n << 16))
    img[:len(rom)] = rom
    # (a region's table and its own code: banks n4h-nBh; its first area's
    # segments and the plugin's code are copied from the plugin's own
    # region at the start, gbd_aot_replicate. A region inside the image has
    # those banks where they are, with no section: nothing to copy)
    secs = sections(rom_banks, n, regs, k)
    assert secs is not None
    for at, to, cnt in secs:
        src = HOME * 16 + to if to < 0x10 else to       # (a segment of the plugin's own region, or a PSRAM bank)
        img[at << 16:(at + cnt) << 16] = ps[src << 16:(src + cnt) << 16]
    for c0 in regs:
        if c0 != HOME and c0 * 16 + 4 < n:
            for to, cnt in ((c0 * 16 + 4, 1), (c0 * 16 + 5 + k, 7 - k)):
                img[to << 16:(to + cnt) << 16] = ps[to << 16:(to + cnt) << 16]
    desc = b'GB2WSC1\0' + head + struct.pack('<I', len(rom)) + bytes([len(secs)]) + b''.join(bytes(x) for x in secs)
    img[(n - 3) << 16:((n - 3) << 16) + len(desc)] = desc
    img[len(img) - len(plugin):] = plugin
    # the footer: this image's size, SRAM for a game with a battery
    # (gb.h: the cartridge types with one), the checksum
    batt = rom[0x147] in (0x03, 0x06, 0x09, 0x0D, 0x0F, 0x10, 0x13, 0x1B, 0x1E, 0x22, 0xFF)
    f = len(img) - 16
    img[f + 10] = ROM_SIZES.index(n)
    img[f + 11] = 0x02 if batt else 0x00
    s = sum(img[:-2]) & 0xFFFF
    img[-2:] = struct.pack('<H', s)
    assert len(img) == n << 16
    open(a.out, 'wb').write(img)
    print('%s: %d KiB, the game %d KiB, %d blocks given, %d translated%s' % (a.out, len(img) >> 10, len(rom) >> 10,
          len(blocks), len(done & set(blocks)), ', regions %s' % ' '.join('%Xh' % c for c in regs) if regs else ''))
    if not a.keep:
        shutil.rmtree(tmp)

# the code's room in a segment (64 KiB less the routines at its start and
# the 4 KiB a block may take), and a block's size, about (measured: 133
# bytes on average for Bugs Bunny Crazy Castle 2's first area)
SEG_ROOM = 0xF000 - 0x1700
BLOCK = 140
BLOCK0 = 100
BLOCK0_MIN = 84
def regions_plan(rom0, banks, rom_banks, fill, force, given, prio, k_min=0, core=None, n0_max=0):
    """the list for the builder, the regions (port C0h values, the plugin's
    own last), the image's size in 64 KiB banks and the blocks the plan
    leaves out"""
    flat = rom0 + [e for v in banks.values() for e in v]
    order = {e: i for i, e in enumerate(given)}
    per_seg = int(SEG_ROOM * fill) // BLOCK
    # (all in the plugin's own region: seven segments, as milestone 1)
    if not force and len(flat) <= 7 * per_seg:
        return flat, [], pow2(rom_banks + LIN_BANKS + 3 + len(EXTRA)), 0, 0, len(rom0), len(rom0), 0
    # the first area's segments (every region's: k of the seven) against
    # the regions' own: the most blocks in
    # (first the blocks that count most - the first prio given: the run's,
    # the played ones - then the walk's)
    # As many as all the first area's blocks take, five at most: that area
    # is in view whatever the bank, and a block of it left out is the
    # interpreter's all through the game. Its blocks from the highest
    # address down: each ends where the next, already there, starts (about
    # 120 bytes a block so; k_min: one more, after a build that left some
    # out). The segments are counted for the first `core` blocks given
    # (Gb2Wsc.exe: the run's, the played ones, the walk's first two tiers;
    # here all of them unless --core says); the rest of the first area's -
    # the raw ROM's tier finds a start every few bytes of what is data -
    # are taken in their order while there is room (n0_max: fewer, after a
    # build that left some of those taken out: from the highest address
    # down they would be the lowest, the game's start)
    per0 = int(SEG_ROOM * fill) // BLOCK0
    core0 = len(rom0) if core is None else sum(1 for e in rom0 if order[e] < core)
    k = min(5, max(1, k_min, (core0 + per0 - 1) // per0))
    all0 = len(rom0)
    cap0 = int(SEG_ROOM * fill) // BLOCK0_MIN
    n0 = min(all0, k * cap0)
    if n0_max: n0 = min(n0, n0_max)
    rom0 = sorted(rom0[:n0], key=lambda e: (struct.unpack('<HH', e)[1], -struct.unpack('<HH', e)[0]))
    # The regions there can be, in an image of 4 MiB (PSRAM banks 0-3Fh,
    # the plugin's own region at 70h-7Fh). Inside the image first: port
    # C0h 1 to 3, banks n4h-nBh of the file itself above the game - the
    # builder's banks written where they are, nothing copied at the start.
    # Then above it, C0h 4 to 6, as many as the file has room to keep
    # (their own banks, copied up at the start).
    size = IMG_BANKS
    if rom_banks + LIN_BANKS + 3 + len(EXTRA) > size: sys.exit('the game is too big for an image of 4 MiB')
    low = [c for c in (1, 2, 3) if c * 16 + 4 >= rom_banks]
    high = [4, 5, 6]
    while high and sections(rom_banks, size, low + high + [HOME], k) is None: high.pop()
    if sections(rom_banks, size, low + [HOME], k) is None: sys.exit('no room for the regions')
    cands = low + high
    regs = cands + [HOME]
    n_reg = len(regs)
    if force: n_reg = min(force, n_reg); regs = cands[:n_reg - 1] + [HOME]
    own = (7 - k) * per_seg
    groups, cur = [], []
    if force:
        # (a test: the banks dealt out to the regions in turn)
        groups = [[] for _ in range(n_reg)]
        for i, v in enumerate(banks.values()): groups[i % n_reg] += v
    else:
        for key, v in banks.items():
            if cur and len(cur) + len(v) > own:
                groups.append(cur); cur = []
            cur += v
        if cur: groups.append(cur)
        if len(groups) > n_reg:
            # (more than the regions hold: the banks still in the order
            # they first come - the run's order, so banks used one after
            # the other are in one region and the region changes less
            # often (dealt out by size, Super Mario Land 2 changed region
            # 56,247 times in 1,900 frames for 4,271) - cut into as many
            # runs as there are regions, each with its share of the blocks
            # that count (the first `core` given); in each region the
            # blocks in the order they were given - the run's, the played
            # ones, the walk's by tier - so that what is left out is the
            # last)
            wt = [sum(1 for e in v if core is None or order[e] < core) or 1 for v in banks.values()]
            total, acc, gi = sum(wt), 0, 0
            groups = [[] for _ in range(n_reg)]
            for v, w in zip(banks.values(), wt):
                while gi < n_reg - 1 and (2 * acc + w) * n_reg > 2 * total * (gi + 1): gi += 1
                groups[gi] += v
                acc += w
            groups = [g for g in groups if g]
            for g in groups: g.sort(key=order.get)
    lost = all0 - n0 + sum(max(0, len(g) - own) for g in groups[:n_reg]) + sum(len(g) for g in groups[n_reg:])
    lst = [struct.pack('<HH', 0xFFFF, 0xFD00 | (5 + k))] + list(rom0)
    if len(groups) < n_reg: regs = regs[:len(groups) - 1] + [HOME]     # (fewer: those inside the image first)
    # (patch 459: the banks that come first are the plugin's own region's -
    # the one whole from the start, with nothing to wait for; its blocks
    # still last in the list: the builder makes the other regions from its
    # table while that has the first area's blocks only)
    pairs = list(zip([HOME] + regs[:-1], groups))
    for c0, g in pairs[1:] + pairs[:1]:
        lst.append(struct.pack('<HH', 0xFFFF, 0xFE00 | c0))
        lst += g
    return lst, regs, size, lost, k, n0, core0, cap0

IMG_BANKS = 64
SECS_MAX = 16

def sections(rom_banks, size, regs, k=0):
    """where the image keeps what is copied at its start - the plugin's own
    region's banks (to the linear area's segments 4h-Dh) and, of the
    regions above the image, each one's own banks: its table (n4h) and
    its code after the first area's k segments, which gbd_aot_replicate
    copies from the plugin's region. (file bank, segment or PSRAM bank,
    banks), in pieces where the room is in pieces. The room: after the
    game, before the description, but for the own banks of the regions
    inside the image. None: no room"""
    used = set(range(rom_banks)) | set(range(size - 3, size))
    want = [(4, LIN_BANKS)] + EXTRA
    for c0 in regs:
        if c0 == HOME: continue
        own = [(c0 * 16 + 4, 1), (c0 * 16 + 5 + k, 7 - k)]
        if c0 * 16 + 4 < size:
            for to, cnt in own: used |= set(range(to, to + cnt))
        else: want += own
    # (patch 459: the banks the plugin fills in the regions inside the image
    # when it makes them whole - the first area's k segments, C000h, the
    # plugin's code - are taken last: what is kept there has to be copied
    # out before, and the regions above are copied only when wanted)
    fill = set()
    for c0 in regs:
        if c0 != HOME and c0 * 16 + 4 < size:
            fill |= set(c0 * 16 + s for s in list(range(5, 5 + k)) + [0xC, 0xE, 0xF])
    room = [b for b in range(size) if b not in used and b not in fill] + [b for b in range(size) if b not in used and b in fill]
    secs, i = [], 0
    for to, cnt in want:
        while cnt:
            if i >= len(room): return None
            n = 1
            while n < cnt and i + n < len(room) and room[i + n] == room[i] + n: n += 1
            secs.append((room[i], to, n))
            i += n; to += n; cnt -= n
    return secs if len(secs) <= SECS_MAX else None

def pow2(x, quiet=False):
    n = next((v for v in ROM_SIZES if v >= x and not (v & (v - 1))), None)
    if n is None or n > 64:
        if quiet: return None
        sys.exit('the game is too big for an image of 4 MiB')
    return n

if __name__ == '__main__':
    main()
