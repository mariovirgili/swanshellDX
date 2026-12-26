#!/usr/bin/env python3
"""z80dyn: .dyn files for the Z80 plugins, without playing.

ggswan, smsswan, sgswan, cvswan and msxswan keep next to a game a .dyn
file: the blocks of the game's code their translator has translated, in
the order it met them (ws/main.c dyn_save), translated again before the
game starts. Until now one came only from playing on the console.

This runs each game with the plugin's own translator (the libraries of
this folder, the translated code in Unicorn as drcsys.py runs it), its
keys pressed for it, and writes the file the plugin would write: the same
blocks, cut where the plugin cuts them, in the same order.

usage: z80dyn.py [-o DIR] [-frames N] [-passes N] [-fill P] [-max N]
                 [-played] [-r] [-jobs N] [-force] game-or-folder ...

  -o DIR     where the files go (dyn): DIR/GG, DIR/SMS, DIR/SG, DIR/CV and
             DIR/MSX, as /NILESWAN/DYN has them on the card
  -frames N  frames a pass (6000)
  -passes N  passes (3): the first presses the keys as someone who starts
             the game and plays, the others at random
  -fill P    the file is cut to the blocks that fill P percent of the
             plugin's code cache (50; and to what the plugin translates of
             a .dyn at the start: all the cache's banks but the last, 2 of
             msxswan's 5): room left for what the game translates in play
  -max N     and to N blocks at most (0: no limit)
  -played    a .dyn next to the game (played) is kept: its blocks first
  -r         the folders' subfolders too
  -jobs N    games run side by side (the PC's cores)
  -force     games that have a file in DIR already are done again

A game is run by the plugin its extension starts (launch_router.c): .gg,
.sms, .sg, .col, .mx1 and .rom. The libraries are made by `make` here.
"""
import ctypes, os, random, subprocess, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
# extension -> library, the plugin's kind (main.c ST_KIND), /NILESWAN/DYN's folder
SYSTEMS = {
    '.gg':  ('libdrcsys.so',     'G', 'GG'),
    '.sms': ('libdrcsys_sms.so', 'S', 'SMS'),
    '.sg':  ('libdrcsys_sg.so',  '1', 'SG'),
    '.col': ('libdrcsys_cv.so',  'C', 'CV'),
    '.mx1': ('libdrcsys_msx.so', 'M', 'MSX'),
    '.rom': ('libdrcsys_msx.so', 'M', 'MSX'),
}
UP, DOWN, LEFT, RIGHT, B1, B2, START = 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x80
def pad(d):   # (ColecoVision: a key of the keypad, as drcsys.c takes it)
    return 0x1000 | (d << 8)

def start_key(kind, n):
    """the key that starts a game (the n-th time it is pressed)"""
    if kind == 'G':
        return START
    if kind == 'C':
        return pad(1 + n % 2) if n % 3 else pad(1)
    return B1

def keys_played(kind, frames):
    """pass 1: the keys of someone who starts the game and plays it"""
    out = [0] * min(frames, 180)
    steps = [('start', 8, 52), (B1, 8, 52), (RIGHT | B1, 60, 0), (RIGHT, 60, 0), (RIGHT | B2, 30, 30),
             (B1, 8, 22), (DOWN, 30, 0), (LEFT, 45, 0), (UP, 30, 0), (B2, 8, 52), (RIGHT | B1, 90, 0),
             (UP | B1, 20, 10), (LEFT | B2, 30, 0), (DOWN | B1, 20, 10), (RIGHT, 120, 0), (B1 | B2, 8, 22)]
    n = 0
    while len(out) < frames:
        for k, hold, rest in steps:
            if k == 'start':
                k = start_key(kind, n)
                n += 1
                # (the Game Gear's START pauses a game being played: twice)
                out += [k] * hold + [0] * rest + ([k] * hold + [0] * rest if kind == 'G' and n > 2 else [])
            else:
                out += [k] * hold + [0] * rest
    return out[:frames]

def keys_random(kind, frames, seed):
    """the other passes: keys at random, in runs of a few frames to a second"""
    rnd = random.Random(seed)
    out = [0] * rnd.randrange(30, 240)
    dirs = [0, 0, UP, DOWN, LEFT, RIGHT, RIGHT, UP | RIGHT, DOWN | RIGHT, UP | LEFT, DOWN | LEFT]
    buts = [0, 0, B1, B1, B2, B1 | B2]
    n = 0
    while len(out) < frames:
        r = rnd.random()
        if r < 0.08:
            k = start_key(kind, rnd.randrange(8) if kind == 'C' else n)
            n += 1
            gap = rnd.randrange(20, 50)
            out += [k] * 8 + [0] * gap
            if kind == 'G' and rnd.random() < 0.7:
                out += [k] * 8 + [0] * gap
        elif r < 0.10 and kind in 'S1':
            # (the Pause button of the Master System and the SG-1000: twice)
            gap = rnd.randrange(20, 50)
            out += [START] * 8 + [0] * gap + [START] * 8 + [0] * gap
        elif r < 0.12 and kind == 'C':
            out += [pad(rnd.choice([0, 3, 4, 5, 6, 7, 8, 9, 10, 11]))] * 8 + [0] * 20
        elif r < 0.20:
            out += [0] * rnd.randrange(30, 180)
        else:
            out += [rnd.choice(dirs) | rnd.choice(buts)] * rnd.randrange(4, 60)
    return out[:frames]

def one_pass(lib_path, rom, out, kind, frames, npass):
    """a pass, in a process of its own: the library has one game at a time"""
    sys.path.insert(0, HERE)
    from drcsys import load, X86
    lib = load(lib_path)
    for fn in ("sys_cache_pos", "sys_cache_room"):
        getattr(lib, fn).restype = ctypes.c_uint32
    if not lib.sys_init(rom.encode(), 1, 0):
        print("refused")
        return 2
    had = lib.sys_dyn(out.encode()) if os.path.exists(out) else 0
    x86 = X86(lib)
    seed = zlib.crc32(os.path.basename(rom).encode()) + npass
    keys = keys_played(kind, frames) if npass == 1 else keys_random(kind, frames, seed)
    added = 0
    for fr in range(frames):
        lib.sys_frame(keys[fr])
        if fr % 120 == 119:
            # (often: a flush forgets the blocks not written yet)
            added += max(0, lib.sys_dyn_save(out.encode(), ord(kind)))
    added += max(0, lib.sys_dyn_save(out.encode(), ord(kind)))
    print("pass %d: %d blocks there, %d added, %d flushes" % (npass, max(had, 0), added, lib.sys_stat(1)))
    return 0

def measure(lib_path, rom, path):
    """how many of the file's blocks the plugin translates at the start,
    and where each leaves the code cache (the place after it, in bytes)"""
    sys.path.insert(0, HERE)
    from drcsys import load
    lib = load(lib_path)
    for fn in ("sys_cache_pos", "sys_cache_room"):
        getattr(lib, fn).restype = ctypes.c_uint32
    if not lib.sys_init(rom.encode(), 1, 0):
        return 2
    b = open(path, 'rb').read()
    room = lib.sys_cache_room()
    banks, per = room >> 16, room & 0xFFFF
    # (what a .dyn may fill: all the banks but the last, 2 for msxswan)
    allow = (2 if b[3:4] == b'M' else banks - 1) * per
    start = lib.sys_cache_pos() & 0xFFFF
    tmp = path + ".one"
    ends = []
    # the file's records one more at a time would be slow: the whole file
    # once, the cache's place read after each record through a file of one
    sp = b''
    for i in range(4, len(b) - 2, 3):
        if b[i + 2] == 0xFD:
            sp = b[i:i + 3]
    for i in range(4, len(b) - 2, 3):
        rec = b[i:i + 3]
        if rec[2] == 0xFD:
            continue
        open(tmp, 'wb').write(b[:4] + sp + rec)
        ok = lib.sys_dyn(tmp.encode())
        pos = lib.sys_cache_pos()
        # (a block the plugin does not translate at the start: past the end)
        ends.append((pos >> 16) * per + (pos & 0xFFFF) - start if ok or pos >> 16 < allow // per else allow + 1)
    if os.path.exists(tmp):
        os.remove(tmp)
    print("measure %d %d %s" % (allow, banks * per, ' '.join(str(e) for e in ends)))
    return 0

def cut(path, keep):
    """the file's first `keep` block records, and the last SP record"""
    b = open(path, 'rb').read()
    out, sp, n = bytearray(b[:4]), b'', 0
    for i in range(4, len(b) - 2, 3):
        rec = b[i:i + 3]
        if rec[2] == 0xFD:
            sp = rec
        elif n < keep:
            out += rec
            n += 1
    open(path, 'wb').write(bytes(out) + sp)
    return n

def records(path):
    b = open(path, 'rb').read()
    return sum(1 for i in range(4, len(b) - 2, 3) if b[i + 2] != 0xFD)

def do_game(rom, out_dir, opt):
    ext = os.path.splitext(rom)[1].lower()
    lib, kind, folder = SYSTEMS[ext]
    lib = os.path.join(HERE, lib)
    name = os.path.splitext(os.path.basename(rom))[0] + ".dyn"
    os.makedirs(os.path.join(out_dir, folder), exist_ok=True)
    out = os.path.join(out_dir, folder, name)
    if os.path.exists(out) and not opt['force']:
        return "%s: there already" % name
    if os.path.exists(out):
        os.remove(out)
    beside = os.path.splitext(rom)[0] + ".dyn"
    if opt['played'] and os.path.exists(beside):
        b = open(beside, 'rb').read()
        if b[:4] == b'DYN' + kind.encode():
            open(out, 'wb').write(b)
    note = ""
    for p in range(1, opt['passes'] + 1):
        try:
            r = subprocess.run([sys.executable, os.path.abspath(__file__), "--pass", lib, rom, out, kind,
                                str(opt['frames']), str(p)], capture_output=True, text=True,
                               timeout=120 + opt['frames'] // 5)
        except subprocess.TimeoutExpired:
            note = " (pass %d stopped: too long)" % p
            break
        if "refused" in r.stdout:
            return "%s: refused (the plugin's loader does not take it)" % name
        if r.returncode:
            # (the translated code went astray: what was written before is kept)
            note = " (pass %d stopped: %s)" % (p, (r.stdout + r.stderr).strip().splitlines()[-1][:80] if (r.stdout + r.stderr).strip() else "no word")
            break
    if not os.path.exists(out):
        return "%s: nothing written%s" % (name, note)
    total = records(out)
    r = subprocess.run([sys.executable, os.path.abspath(__file__), "--measure", lib, rom, out],
                       capture_output=True, text=True)
    keep = total
    for line in r.stdout.splitlines():
        if line.startswith("measure "):
            v = line.split()
            limit, ends = min(int(v[1]), int(v[2]) * opt['fill'] // 100), [int(x) for x in v[3:]]
            keep = sum(1 for e in ends if e <= limit)
    if opt['max'] and keep > opt['max']:
        keep = opt['max']
    cut(out, keep)   # (and one SP record, the last, of those the passes wrote)
    return "%s: %d blocks%s%s" % (name, keep, " of %d found" % total if keep < total else "", note)

def main():
    a = sys.argv[1:]
    if a and a[0] == "--pass":
        sys.exit(one_pass(a[1], a[2], a[3], a[4], int(a[5]), int(a[6])))
    if a and a[0] == "--measure":
        sys.exit(measure(a[1], a[2], a[3]))
    opt = {'frames': 6000, 'passes': 3, 'fill': 50, 'max': 0, 'played': False, 'force': False}
    out_dir, deep, jobs, games = "dyn", False, 1, []
    i = 0
    while i < len(a):
        if a[i] in ("-frames", "-passes", "-fill", "-max"):
            opt[a[i][1:]] = int(a[i + 1]); i += 2
        elif a[i] == "-o":
            out_dir = a[i + 1]; i += 2
        elif a[i] == "-jobs":
            jobs = int(a[i + 1]); i += 2
        elif a[i] in ("-played", "-force"):
            opt[a[i][1:]] = True; i += 1
        elif a[i] == "-r":
            deep = True; i += 1
        elif os.path.isdir(a[i]):
            for root, dirs, files in os.walk(a[i]):
                games += [os.path.join(root, f) for f in sorted(files)]
                if not deep:
                    break
            i += 1
        else:
            games.append(a[i]); i += 1
    games = [g for g in games if os.path.splitext(g)[1].lower() in SYSTEMS]
    if not games:
        print(__doc__)
        sys.exit(1)
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(max(1, jobs)) as ex:
        for line in ex.map(lambda g: do_game(g, out_dir, opt), games):
            print(line, flush=True)

if __name__ == "__main__":
    main()
