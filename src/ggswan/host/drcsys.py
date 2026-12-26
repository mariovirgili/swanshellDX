#!/usr/bin/env python3
"""Whole-system test of the recompiler (see drcsys.c).

Runs a game for some frames with the recompiler (translated code executed
in Unicorn, 16-bit x86) and, separately, with the interpreter; writes
screenshots side by side (interpreter | recompiler) and prints statistics.

usage: drcsys.py libdrcsys.so rom.gg frames out_prefix [keyscript] [every]
  [--dyn file: its blocks translated first] [--dyn-save file: a .dyn at the end, or its new blocks added]
keyscript: "frame:hexkeys,..." (GG_KEY_* bits, e.g. 80 = Start)
  [--flags-left: the recompiler's exits build only the flags read after
   them (patch 524), and an interrupt's PUSH AF puts the others on the
   stack as they were left: the work RAM may differ from the
   interpreter's there. The frames are compared by screen, VRAM and CRAM,
   and the RAM's bytes that differ are counted: a few, within 64 bytes of
   SP, or the frame is reported.]
  [--flags-all: with all the flags built at every exit, as before patch
   524; --ref-flags-all: the reference is the recompiler too, the same
   build with its links, and builds all the flags: with --flags-left the
   two must then differ in nothing but those bytes by SP]
"""
import ctypes, sys, time
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UcError
from unicorn.x86_const import *

# (the command line is read only when this is the program run: z80dyn.py
# takes load and X86 from here)
MAIN = __name__ == "__main__"
if MAIN:
    LIB, ROM, FRAMES, PREFIX = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
    KEYS = sys.argv[5] if len(sys.argv) > 5 else ""
    EVERY = int(sys.argv[6]) if len(sys.argv) > 6 else 60
    CHECK = "--check" in sys.argv
    FLAGS_LEFT = "--flags-left" in sys.argv
    PCS = "--pcs" in sys.argv
    TRACE_AT = int(sys.argv[sys.argv.index("--trace") + 1]) if "--trace" in sys.argv else None
def parse_key(v):
    if v == '-':
        return 0
    if len(v) >= 2 and v[0] in 'KkYy':
        c = v[1]
        if '0' <= c <= '9': return 0x1000 | ((ord(c) - ord('0')) << 8)
        if c == '*': return 0x1A00
        if c == '#': return 0x1B00
        return 0
    return int(v, 16)
if MAIN:
    keys = dict((int(k.split(':')[0]), parse_key(k.split(':')[1])) for k in KEYS.split(',')) if KEYS else {}

def load(path):
    lib = ctypes.CDLL(path)   # (two different copies: see main)
    for fn in ("sys_fb", "sys_fb_end", "sys_iram", "sys_psram", "sys_sram", "sys_ports"):
        getattr(lib, fn).restype = ctypes.c_void_p
    # (libraries built before sfswan have no sys_ram: the work RAM then)
    if hasattr(lib, 'sys_ram'):
        lib.sys_ram.restype = ctypes.c_void_p
        lib.ram = lambda: ctypes.string_at(lib.sys_ram(), lib.sys_ram_size())
    else:
        lib.ram = lambda: ctypes.string_at(lib.sys_iram() + 0x8000, 0x2000)
    lib.sys_init.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int]
    lib.sys_digest.restype = ctypes.c_uint32
    if hasattr(lib, 'sys_digest_video'):
        lib.sys_digest_video.restype = ctypes.c_uint32
    lib.sys_stat.restype = ctypes.c_uint32
    lib.sys_code_version.restype = ctypes.c_uint32
    return lib

CODE_SEG, SENTINEL_SEG = 0x4000, 0xD000

class X86:
    def __init__(self, lib):
        self.lib = lib
        self.iram = lib.sys_iram(); self.psram = lib.sys_psram(); self.sram = lib.sys_sram()
        self.ports = (ctypes.c_uint8 * 256).from_address(lib.sys_ports())
        self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        self.uc.mem_map_ptr(0x00000, 0x10000, 7, self.iram)
        self.uc.mem_map_ptr(0x100000, 0x10000, 7, self.iram)
        for i in range(8):   # code banks, block table, self-check copy
            self.uc.mem_map_ptr((CODE_SEG + i * 0x1000) << 4, 0x10000, 7, self.psram + (20 + i) * 0x10000)
        self.uc.mem_map(SENTINEL_SEG << 4, 0x1000)
        self.uc.mem_write(SENTINEL_SEG << 4, b'\xF4')
        self.windows = {}
        self.code_version = None
        self.cb = ctypes.CFUNCTYPE(None, ctypes.c_uint16)(self.run)
        from unicorn import UC_HOOK_INTR
        self.uc.hook_add(UC_HOOK_INTR, self.helper)
        # OUT in the generated code (the mapper routines: the WS windows)
        from unicorn import UC_HOOK_INSN
        self.uc.hook_add(UC_HOOK_INSN, self.port_out, None, 1, 0, UC_X86_INS_OUT)
        lib.sys_set_callback(self.cb)
        self.x86_instr = 0
        self.calls = 0

    def entry_seg(self):
        return (ctypes.c_uint16 * 2).in_dll(self.lib, "drc_entry")[1]

    def map_window(self, base, ptr):
        if self.windows.get(base) == ptr:
            return
        if base in self.windows:
            self.uc.mem_unmap(base, 0x10000)
        self.uc.mem_map_ptr(base, 0x10000, 7, ptr)
        self.windows[base] = ptr

    def helper(self, uc, intno, ud):
        # int 80h in the HCALL stub: the helper, then the windows again
        self.lib.sys_helper_direct()
        self.map_windows()
        v = self.lib.sys_code_version()
        if v != self.code_version:
            uc.ctl_flush_tb()
            self.code_version = v

    def port_out(self, uc, port, size, value, ud):
        for i in range(size):
            self.ports[(port + i) & 255] = (value >> (8 * i)) & 255
        if 0xC0 <= port <= 0xD5:   # (the bank ports: D0h-D5h)
            self.map_windows()

    def map_windows(self):
        p = self.ports
        ram_bank = p[0xD0] | (p[0xD1] << 8)
        if p[0xCE] & 1:
            self.map_window(0x10000, self.psram + (ram_bank & 31) * 0x10000)
        else:
            self.map_window(0x10000, self.sram + (ram_bank & 7) * 0x10000)
        self.map_window(0x20000, self.psram + ((p[0xD2] | p[0xD3] << 8) & 31) * 0x10000)
        self.map_window(0x30000, self.psram + ((p[0xD4] | p[0xD5] << 8) & 31) * 0x10000)

    def run(self, offset):
        self.map_windows()
        v = self.lib.sys_code_version()
        if v != self.code_version:
            self.uc.ctl_flush_tb()
            self.code_version = v
        uc = self.uc
        # (the z80 structure's mirror: C000h, elsewhere in sgswan's library)
        za = self.lib.sys_z80_addr() if hasattr(self.lib, "sys_z80_addr") else 0xC000
        z = ctypes.string_at(self.iram + za, 22)
        r16 = lambda o: z[o] | z[o + 1] << 8
        uc.reg_write(UC_X86_REG_AX, r16(0)); uc.reg_write(UC_X86_REG_CX, r16(2))
        uc.reg_write(UC_X86_REG_DX, r16(4)); uc.reg_write(UC_X86_REG_BX, r16(6))
        uc.reg_write(UC_X86_REG_BP, r16(20))
        es = self.lib.sys_enter_es() if hasattr(self.lib, "sys_enter_es") else 0
        for r, val in ((UC_X86_REG_DS, 0), (UC_X86_REG_SS, 0), (UC_X86_REG_ES, es or 0x5555)):
            uc.reg_write(r, val)
        # far return address -> sentinel (HLT)
        uc.mem_write(0xEFFC, bytes([0, 0, SENTINEL_SEG & 255, SENTINEL_SEG >> 8]))
        uc.reg_write(UC_X86_REG_SP, 0xEFFC)   # (free IRAM, like the C stack)
        seg = self.entry_seg()
        uc.reg_write(UC_X86_REG_CS, seg)
        self.calls += 1
        try:
            uc.emu_start((seg << 4) + offset, SENTINEL_SEG << 4, count=2000000)
        except UcError as e:
            print("x86 crash: %s at %04X:%04X" % (e, uc.reg_read(UC_X86_REG_CS), uc.reg_read(UC_X86_REG_IP)))
            import os
            os._exit(1)   # (an exception would be lost inside the ctypes callback)

VIEW_W = 160   # (the view's width: 224 for smsswan, from the library)

def write_ppm(path, a, b):
    with open(path, 'wb') as f:
        f.write(b"P6\n%d %d\n255\n" % (VIEW_W * 2 + 8, 144))
        n = VIEW_W * 3
        for y in range(144):
            f.write(a[y * n:(y + 1) * n] + bytes(24) + b[y * n:(y + 1) * n])

def main():
    import shutil, os, tempfile
    # two independent copies of the library: interpreter and recompiler
    tmp = tempfile.mkdtemp()
    # --ref-lib PATH: the reference is another build (with the recompiler,
    # without links: the two must give the same results)
    REF_LIB = sys.argv[sys.argv.index("--ref-lib") + 1] if "--ref-lib" in sys.argv else None
    shutil.copy(REF_LIB or LIB, tmp + "/a.so"); shutil.copy(LIB, tmp + "/b.so")
    ref = load(tmp + "/a.so")
    drc = load(tmp + "/b.so")
    global VIEW_W
    if hasattr(drc, "sys_view_w"):
        VIEW_W = drc.sys_view_w()
    # reference: interpreter stopping at every line; tested: the recompiler
    # (or with --interp the interpreter) stopping only where timing matters
    every = 1 if "--every-line" in sys.argv else 0
    REF_ALL = "--ref-flags-all" in sys.argv
    ref_drc = "--ref-drc" in sys.argv or REF_LIB is not None or REF_ALL
    assert ref.sys_init(ROM.encode(), 1 if ref_drc else 0, 0 if ref_drc else 1)
    assert drc.sys_init(ROM.encode(), 0 if "--interp" in sys.argv else 1, every)
    if "--dyn" in sys.argv:
        # (a .dyn's blocks translated before the first frame, as the plugin does)
        print("dyn: %d blocks translated before the start" % drc.sys_dyn(sys.argv[sys.argv.index("--dyn") + 1].encode()))
    if ref_drc:
        # reference: the recompiler too, without links (and dynamic lookups)
        # (--same-code: with them, as the tested one: at the end the two
        # code caches are compared byte by byte, what the translator wrote
        # for one build against the other's)
        if REF_ALL:
            ref.sys_flags_all(1)
        elif "--same-code" not in sys.argv:
            ref.sys_nolinks(1)
        x86_ref = X86(ref)
    if "--follow" in sys.argv:
        # JP/JR followed inside blocks (off by default): the tested one only
        drc.sys_options(0, 0)
    if "--selfcheck" in sys.argv:
        drc.sys_check(1)
    if "--nolinks" in sys.argv:
        drc.sys_nolinks(1)
    if "--flags-all" in sys.argv:
        drc.sys_flags_all(1)

    x86 = X86(drc)
    t0 = time.time()
    same = 0
    same_screen = 0
    first_diff = [None]
    cur_keys = [0]
    for fr in range(FRAMES):
        if fr in keys:
            cur_keys[0] = keys[fr]
        kk = cur_keys[0]
        ref.sys_frame(kk)
        drc.sys_trace(1 if TRACE_AT is not None and fr == TRACE_AT else 0)
        drc.sys_frame(kk)
        if PCS and fr % 10 == 0:
            za = ctypes.string_at(ref.sys_iram() + 0, 0)
            print(fr, "ref pc %04X" % ref.sys_pc(), "drc pc %04X" % drc.sys_pc(), "fb same" if ctypes.string_at(ref.sys_fb(), 69120) == ctypes.string_at(drc.sys_fb(), 69120) else "fb DIFF")
        if CHECK:
            ra = ref.ram()
            rb = drc.ram()
            if ra != rb:
                d = [i for i in range(len(ra)) if ra[i] != rb[i]]
                base = 0xC000 if len(ra) == 0x2000 else 0x6000 if len(ra) == 0x400 else 0
                print("frame %d: RAM differs at %d bytes, first %04X (%02X/%02X): %s" % (fr + 1, len(d), base + d[0], ra[d[0]], rb[d[0]],
                      ' '.join('%04X' % (base + x) for x in d[:12])))
                break
        if "--map" in sys.argv:
            mb = drc.host_map_check()
            if mb:
                nmap = globals().setdefault('nmap', [0]); nmap[0] += 1
                if nmap[0] <= 12:
                    print("frame %d: %d WS map entries differ from the GG name table (ref %d)" % (fr + 1, mb, ref.host_map_check()))
        if "--pal" in sys.argv:
            pb = drc.host_pal_check()
            npal = globals().setdefault('npal', [0, 0]); npal[1] += 1
            if pb:
                npal[0] += 1
                if npal[0] <= 12:
                    print("frame %d: %d colors of the WS palette are not the Game Gear's (ref %d)" % (fr + 1, pb, ref.host_pal_check()))
        if "--splits" in sys.argv:
            sa = (ctypes.c_uint8 * 49)(); sb = (ctypes.c_uint8 * 49)()
            ref.sys_splits(sa); drc.sys_splits(sb)
            la = list(sa)[:1 + 2 * sa[0]]; lb = list(sb)[:1 + 2 * sb[0]]
            if la != lb:
                nspl = globals().setdefault('nspl', [0]); nspl[0] += 1
                if nspl[0] <= 12:
                    print("frame %d splits: ref %s drc %s" % (fr + 1, la, lb))
        a = ctypes.string_at(ref.sys_fb_end(), VIEW_W * 144 * 3)
        b = ctypes.string_at(drc.sys_fb_end(), VIEW_W * 144 * 3)
        if a == b:
            same_screen += 1
        elif "--show-diff" in sys.argv:
            print("  frame %d: %d pixels differ" % (fr + 1, sum(1 for i in range(0, len(a), 3) if a[i:i + 3] != b[i:i + 3])))
        if FLAGS_LEFT:
            ra = ref.ram(); rb = drc.ram()
            fl = globals().setdefault('fl', [0, 0, 0, 0])   # frames with bytes, most bytes, frames reported, bytes not F's
            # (a reference library from before patch 524: the screen only, and no SP of its own)
            old_ref = not hasattr(ref, 'sys_digest_video')
            ok = a == b and (old_ref or ref.sys_digest_video() == drc.sys_digest_video())
            ref_sp = drc.sys_sp() if old_ref else ref.sys_sp()
            if ra != rb:
                d = [i for i in range(len(ra)) if ra[i] != rb[i]]
                base = 0xC000 if len(ra) == 0x2000 else 0x6000 if len(ra) == 0x400 else 0
                sp = drc.sys_sp()
                mask = len(ra) - 1
                far = [x for x in d if ((base + x - sp + 64) & mask) >= 128]
                fl[0] += 1; fl[1] = max(fl[1], len(d))
                if far or len(d) > 8 or sp != ref_sp:
                    ok = False
                    fl[2] += 1; fl[3] += len(far)
                    if fl[2] <= 12:
                        print("frame %d: RAM differs at %d bytes, %d of them not by SP (%04X; the reference's %04X): %s" % (fr + 1, len(d), len(far), sp, ref_sp,
                              ' '.join('%04X:%02X/%02X' % (base + x, ra[x], rb[x]) for x in (far or d)[:8])))
            if ok:
                same += 1
            elif first_diff[0] is None:
                first_diff[0] = fr + 1
        elif a == b and ref.sys_digest() == drc.sys_digest():
            same += 1
        elif first_diff[0] is None:
            first_diff[0] = fr + 1
        if EVERY and (fr + 1) % EVERY == 0:
            diff = sum(1 for i in range(0, len(a), 3) if a[i:i + 3] != b[i:i + 3])
            print("frame %5d: %5.1f%% pixels differ  (blocks %d, flushes %d, interpreted %d, block calls %d, %.1fs)"
                  % (fr + 1, diff * 100 / (VIEW_W * 144), drc.sys_stat(0), drc.sys_stat(1), drc.sys_stat(2),
                     x86.calls, time.time() - t0))
            write_ppm("%s_%05d.ppm" % (PREFIX, fr + 1), a, b)
    if "--same-code" in sys.argv:
        ca = ctypes.string_at(ref.sys_psram() + 20 * 0x10000, 7 * 0x10000)
        cb = ctypes.string_at(drc.sys_psram() + 20 * 0x10000, 7 * 0x10000)
        nd = sum(1 for i in range(len(ca)) if ca[i] != cb[i])
        used = sum(1 for i in range(len(ca)) if cb[i])
        print("code caches and block table: %d bytes differ (%d not 0, blocks %d / %d)"
              % (nd, used, ref.sys_stat(0), drc.sys_stat(0)))
    if "--pal" in sys.argv:
        print("palette: %d frames of %d with a color that is not the Game Gear's" % tuple(globals().get('npal', [0, 0])))
    print("sprite collision check used: interpreter %d, recompiler %d" % (ref.sys_stat(3), drc.sys_stat(3)))
    if FLAGS_LEFT:
        fl = globals().get('fl', [0, 0, 0, 0])
        print("flags left: %d frames with RAM bytes that differ by SP (at most %d bytes), %d frames reported"
              % (fl[0] - fl[2], fl[1], fl[2]))
    print("identical screens: %d of %d; identical screen and RAM/VRAM/CRAM: %d (first different: %s)"
          % (same_screen, FRAMES, same, first_diff[0]))
    sys.stdout.flush()
    drc.sys_tr_report()
    sys.stdout.flush()
    drc.sys_step_report()
    sys.stdout.flush(); drc.sys_hs_report()
    sys.stdout.flush(); drc.sys_ram_report()
    sys.stdout.flush()
    open(PREFIX + '_ram.bin', 'wb').write(drc.ram())
    if "--dyn-save" in sys.argv:
        # (the .dyn the plugin would write now: its kind by the library)
        kind = 'M' if '_msx' in LIB else 'F' if '_sf' in LIB else 'C' if '_cv' in LIB else '1' if '_sg' in LIB else 'S' if '_sms' in LIB else 'G'
        print("dyn: %d blocks added" % drc.sys_dyn_save(sys.argv[sys.argv.index("--dyn-save") + 1].encode(), ord(kind)))

if MAIN:
    main()
