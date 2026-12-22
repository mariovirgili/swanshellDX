// GB2WSC - a Game Boy game as a .wsc of its own, translated before it runs
// (src/ggswan/GB-AOT.md), as tools/gb2wsc.py makes one, with no Python:
// - the blocks: the game run by tools/gbdyn's Game Boy (GbDynCore.cs), a
//   played .dyn beside the game, the static walk of the ROM
//   (tools/gb_scan.py's three tiers);
// - the builder: the plugin's own .elf run in Unicorn (unicorn.dll, as
//   src/ggswan/host/gbrun.py runs it: the cartridge's windows on PSRAM
//   and SRAM, the linear area by port C0h, the line counter and its
//   interrupts, the card's file calls answered here), translating the
//   whole list and keeping a state before the game's first instruction;
// - the image: the game, the banks of the translation and of the state,
//   a description, the plugin with its tag set and its footer.
// The plugin's settings the image starts with (frameskip, volume, palette,
// border, refresh) are given to the plugin as its .cfg while it builds:
// they are in the state the image starts from.
// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using GbDyn;

namespace Gb2Wsc
{
    public sealed class BuildOptions
    {
        public string Elf, Plugin;      // build/gbswan.elf, dist/NILESWAN/PLUG_GB.BIN (one build)
        public int Frames = 6000, Passes = 3;
        public bool UseOld = true;      // a played .dyn beside the game
        public int Tiers = 2;           // the static walk: -1 none, 0 the walk, 1 pointers after code, 2 the raw ROM
        public double Fill = 0.85;
        public int Regions = 0;         // (a test: regions at least)
        // the plugin's settings at the start (null: the plugin's own)
        public byte[] Cfg;
        public string Bezel;            // a GBBEZEL.BIN, or null
        public string ListsDir;         // (a test: the lists written there as .dyn files)
        public List<string> DynFiles;   // (a test: these lists, not the run and the walk)
        public int Hints = -1;          // 1 the stack in the cartridge's RAM, 2 the cartridge's RAM through pointers; -1: as the run saw
        // 96 or 128: a Color game's image of 6 or 8 MiB, in the layout of the
        // games of 4 MiB (eight regions). 0: 4 MiB - and (patch 502) made
        // again as a big one when more than one in fifty of the blocks seen
        // is left out, kept if it leaves out fewer; a game of 4 MiB is always
        // a big one, the smaller that holds the blocks. 64: 4 MiB and no more
        public int BigSize;
    }

    public sealed class BuildResult
    {
        public string Rom, Out, Error;
        public int Given, Done, SizeKb, RomKb;
        public int Seen, SeenOut;       // the blocks the run saw and the played ones; those of them the image has not
        public string Regions = "";
        public override string ToString()
        {
            if (Error != null) return Path.GetFileName(Rom) + ": " + Error;
            // (patch 496: "of the N seen in the run or played, M left out" -
            // those are translated as the game runs; many, and a bigger
            // image has room for them)
            return string.Format("{0}: {1} KiB, the game {2} KiB, {3} blocks given, {4} translated{5}{6}", Path.GetFileName(Out), SizeKb, RomKb,
                Given, Done, Regions.Length > 0 ? ", regions " + Regions : "",
                Seen > 0 ? string.Format("; of the {0} seen in the run or played, {1} left out", Seen, SeenOut) : "");
        }
    }

    public static class Cfg
    {
        // struct cfg (gb_main.c): "GC", version 1, frameskip, volume, mute,
        // stretch, profiler, sprites, pad[7] (0 the border black, 1 the
        // palette, 2 the screen - 1 an IPS kit, patch 453 -, 4 the refresh,
        // 5 PROFILER SAVE, 6 "pad 4 chosen")
        public static byte[] Make(int frameskip, int volume, bool mute, int palette, bool borderBlack, int refresh, bool ips = false)
        {
            var c = new byte[16];
            c[0] = (byte) 'G'; c[1] = (byte) 'C'; c[2] = 1;
            c[3] = (byte) frameskip; c[4] = (byte) volume; c[5] = (byte) (mute ? 1 : 0);
            c[9] = (byte) (borderBlack ? 1 : 0);
            c[10] = (byte) palette;
            c[11] = (byte) (ips ? 1 : 0);
            c[13] = (byte) refresh;
            c[15] = 1;
            return c;
        }
    }

    static class Uc
    {
        const string Dll = "unicorn";
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_open(int arch, int mode, out IntPtr uc);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_close(IntPtr uc);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_mem_map_ptr(IntPtr uc, ulong addr, UIntPtr size, uint perms, IntPtr ptr);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_mem_unmap(IntPtr uc, ulong addr, UIntPtr size);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_mem_write(IntPtr uc, ulong addr, byte[] bytes, UIntPtr size);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_mem_read(IntPtr uc, ulong addr, byte[] bytes, UIntPtr size);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_reg_read(IntPtr uc, int regid, ref long value);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_reg_write(IntPtr uc, int regid, ref long value);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_emu_start(IntPtr uc, ulong begin, ulong until, ulong timeout, UIntPtr count);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_emu_stop(IntPtr uc);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int uc_hook_add(IntPtr uc, out IntPtr hh, int type, IntPtr callback, IntPtr userData, ulong begin, ulong end, int extra);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern uint uc_version(IntPtr major, IntPtr minor);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern IntPtr uc_strerror(int code);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate uint InCb(IntPtr uc, uint port, int size, IntPtr user);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate void OutCb(IntPtr uc, uint port, int size, uint value, IntPtr user);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] public delegate void CodeCb(IntPtr uc, ulong addr, uint size, IntPtr user);

        public const int REG_AX = 3, REG_CX = 12, REG_DX = 18, REG_SP = 47, REG_IP = 34, REG_CS = 11, REG_SS = 49, REG_EFLAGS = 25;
        public const int HOOK_INSN = 2, HOOK_CODE = 4, INS_IN = 218, INS_OUT = 500;

        public static string Version()
        {
            uint v = uc_version(IntPtr.Zero, IntPtr.Zero);
            return string.Format("{0}.{1}.{2}", v >> 24, (v >> 16) & 255, (v >> 8) & 255);
        }
    }

    // an ELF's sections to load and its symbols (ia16-elf-gcc: 32-bit, little-endian)
    sealed class Elf
    {
        public readonly List<KeyValuePair<uint, byte[]>> Load = new List<KeyValuePair<uint, byte[]>>();
        public readonly Dictionary<string, uint> Syms = new Dictionary<string, uint>();
        public uint Entry;
        public Elf(byte[] d)
        {
            if (d.Length < 52 || d[0] != 0x7F || d[1] != 'E' || d[2] != 'L' || d[3] != 'F' || d[4] != 1)
                throw new Exception("not a 32-bit ELF");
            Entry = BitConverter.ToUInt32(d, 24) & 0xFFFFF;
            int shoff = BitConverter.ToInt32(d, 32), shentsize = BitConverter.ToUInt16(d, 46), shnum = BitConverter.ToUInt16(d, 48);
            for (int i = 0; i < shnum; i++)
            {
                int h = shoff + i * shentsize;
                uint type = BitConverter.ToUInt32(d, h + 4), flags = BitConverter.ToUInt32(d, h + 8), addr = BitConverter.ToUInt32(d, h + 12);
                int off = BitConverter.ToInt32(d, h + 16), size = BitConverter.ToInt32(d, h + 20), link = BitConverter.ToInt32(d, h + 24);
                if (type == 1 && (flags & 2) != 0 && size > 0)
                {
                    var b = new byte[size];
                    Array.Copy(d, off, b, 0, size);
                    Load.Add(new KeyValuePair<uint, byte[]>(addr & 0xFFFFF, b));
                }
                if (type == 2)
                {
                    int sh = shoff + link * shentsize;
                    int stroff = BitConverter.ToInt32(d, sh + 16);
                    for (int s = off; s + 16 <= off + size; s += 16)
                    {
                        int name = BitConverter.ToInt32(d, s);
                        uint val = BitConverter.ToUInt32(d, s + 4);
                        int e = stroff + name;
                        while (d[e] != 0) e++;
                        string nm = Encoding.ASCII.GetString(d, stroff + name, e - stroff - name);
                        if (nm.Length > 0 && !Syms.ContainsKey(nm)) Syms[nm] = val & 0xFFFFF;
                    }
                }
            }
        }
    }

    // the plugin's .elf run as the builder (src/ggswan/host/gbrun.py's
    // machine, what tools/gb2wsc.py asks of it: GBRUN_STREQ=0 and the dump)
    sealed class Builder : IDisposable
    {
        const int LineInsns = 80;
        IntPtr uc;
        readonly IntPtr psram, sram, iram;      // 256 and 8 banks of 64 KiB, the internal RAM
        readonly byte[] ports = new byte[256];
        int bankRam, bankRom0, bankRom1, segMask = 0x7E1F, c0 = 0x3F;
        readonly IntPtr[] win = new IntPtr[4];
        readonly IntPtr[] lin = new IntPtr[16];
        int line, frame, pend;
        bool halted, done;
        string fail;
        ulong lastAddr;
        bool lastHlt;
        readonly Dictionary<ulong, string> hooks = new Dictionary<ulong, string>();
        readonly Elf elf;
        readonly byte[] rom, dyn, cfg, bezel;
        byte[] file;        // the file open (a copy, or the list written)
        int filePos;
        bool fileIsState;
        List<byte> stateFile;
        public byte[] State, Psram;
        Uc.InCb inCb; Uc.OutCb outCb; Uc.CodeCb codeCb;
        readonly Func<bool> cancelled;

        const int PsBanks = 256;
        // big: the plugin started with 8 MiB in view (the ROM banks' mask
        // 7Fh), as an image for a game of 4 MiB is - it then makes the
        // mask FFh, its own region F0h-FFh, the game from bank 20h
        // (gb_main.c, lin_move)
        public Builder(byte[] elfBytes, byte[] rom, byte[] dyn, byte[] cfg, byte[] bezel, Func<bool> cancelled, bool big = false)
        {
            this.rom = rom; this.dyn = dyn; this.cfg = cfg; this.bezel = bezel; this.cancelled = cancelled;
            elf = new Elf(elfBytes);
            if (big) segMask = 0x7E7F;
            psram = Marshal.AllocHGlobal(PsBanks * 0x10000);
            sram = Marshal.AllocHGlobal(8 * 0x10000);
            iram = Marshal.AllocHGlobal(0x10000);
            Zero(psram, PsBanks * 0x10000); Zero(sram, 8 * 0x10000); Zero(iram, 0x10000);
        }
        static void Zero(IntPtr p, int n)
        {
            var z = new byte[0x10000];
            for (int i = 0; i < n; i += 0x10000) Marshal.Copy(z, 0, p + i, 0x10000);
        }
        public void Dispose()
        {
            if (uc != IntPtr.Zero) { Uc.uc_close(uc); uc = IntPtr.Zero; }
            Marshal.FreeHGlobal(psram); Marshal.FreeHGlobal(sram); Marshal.FreeHGlobal(iram);
        }

        static void Check(int e, string what)
        {
            if (e != 0) throw new Exception(what + ": " + Marshal.PtrToStringAnsi(Uc.uc_strerror(e)));
        }
        long Reg(int r) { long v = 0; Uc.uc_reg_read(uc, r, ref v); return v; }
        void SetReg(int r, long v) { Uc.uc_reg_write(uc, r, ref v); }
        byte[] Mem(ulong a, int n) { var b = new byte[n]; Uc.uc_mem_read(uc, a, b, (UIntPtr) n); return b; }
        int Mem16(ulong a) { var b = Mem(a, 2); return b[0] | b[1] << 8; }
        void Put(ulong a, byte[] b) { Uc.uc_mem_write(uc, a, b, (UIntPtr) b.Length); }

        IntPtr Ps(int bank) { return psram + (bank & (PsBanks - 1)) * 0x10000; }
        void SetWin(int i, IntPtr buf)
        {
            if (win[i] == buf) return;
            ulong b = (ulong) i << 16;
            if (win[i] != IntPtr.Zero) Uc.uc_mem_unmap(uc, b, (UIntPtr) 0x10000);
            Check(Uc.uc_mem_map_ptr(uc, b, (UIntPtr) 0x10000, 7, buf), "map");
            win[i] = buf;
        }
        void Remap()
        {
            SetWin(1, (ports[0xCE] & 1) != 0 ? Ps(bankRam) : sram + (bankRam & 7) * 0x10000);
            SetWin(2, Ps(bankRom0));
            SetWin(3, Ps(bankRom1));
        }
        int LB(int n) { return (((c0 << 4) | n) & segMask & 0x1FF) & (PsBanks - 1); }
        void LinMap()
        {
            for (int seg = 4; seg < 16; seg++)
            {
                IntPtr b = Ps(LB(seg));
                if (lin[seg] == b) continue;
                if (lin[seg] != IntPtr.Zero) Uc.uc_mem_unmap(uc, (ulong) seg << 16, (UIntPtr) 0x10000);
                // (read and run only: on the cartridge a write to the linear area does nothing)
                Check(Uc.uc_mem_map_ptr(uc, (ulong) seg << 16, (UIntPtr) 0x10000, 5, b), "map");
                lin[seg] = b;
            }
        }

        uint OnIn(IntPtr u, uint port, int size, IntPtr user)
        {
            port &= 0xFF;
            if (port == 0x02) { Uc.uc_emu_stop(uc); return (uint) line; }
            if (port == 0xB5) return (uint) (ports[0xB5] & 0xF0);       // (no key held)
            if (port == 0xB4) return (uint) pend;
            if (port == 0xE4) return (uint) (size == 2 ? segMask : segMask & 0xFF);
            if (port == 0xC0 && size == 1) return (uint) c0;
            uint v = ports[port];
            return size == 2 ? v | (uint) ports[(port + 1) & 0xFF] << 8 : v;
        }
        void OnOut(IntPtr u, uint port, int size, uint value, IntPtr user)
        {
            for (int i = 0; i < size; i++)
            {
                int p = (int) ((port + i) & 255), v = (int) ((value >> (8 * i)) & 255);
                if (p == 0xB6) { pend &= ~v; continue; }
                ports[p] = (byte) v;
                if (p == 0xC0) { c0 = v; LinMap(); }
                switch (p)
                {
                    case 0xC1: case 0xD0: bankRam = (bankRam & 0xFF00) | v; break;
                    case 0xC2: case 0xD2: bankRom0 = (bankRom0 & 0xFF00) | v; break;
                    case 0xC3: case 0xD4: bankRom1 = (bankRom1 & 0xFF00) | v; break;
                    case 0xD1: bankRam = (bankRam & 0xFF) | v << 8; break;
                    case 0xD3: bankRom0 = (bankRom0 & 0xFF) | v << 8; break;
                    case 0xD5: bankRom1 = (bankRom1 & 0xFF) | v << 8; break;
                }
            }
            int q = (int) (port & 0xFF);
            if (q >= 0xC0 && q <= 0xD5) Remap();
            if (q == 0xE4 || q == 0xE5) { segMask = ports[0xE4] | ports[0xE5] << 8; LinMap(); }
        }

        void Retf(int pop)
        {
            long sp = Reg(Uc.REG_SP);
            int ip = Mem16((ulong) sp), cs = Mem16((ulong) sp + 2);
            SetReg(Uc.REG_SP, sp + 4 + pop);
            SetReg(Uc.REG_CS, cs); SetReg(Uc.REG_IP, ip);
        }
        void Ret(int ax, int pop) { SetReg(Uc.REG_AX, ax); Retf(pop); }

        void OnCode(IntPtr u, ulong addr, uint size, IntPtr user)
        {
            lastAddr = addr;
            lastHlt = size == 1 && Marshal.ReadByte(MemPtr(addr)) == 0xF4;
            string name;
            if (!hooks.TryGetValue(addr, out name)) return;
            long ax = Reg(Uc.REG_AX);
            switch (name)
            {
                case "gb_emulate":
                    // (the state of the image is kept there, before the game's first instruction)
                    Put(elf.Syms["st_req"], new byte[] { 1 });
                    return;
                case "f_open":
                    {
                        byte[] pb = Mem((ulong) Reg(Uc.REG_DX), 260);
                        int n = Array.IndexOf(pb, (byte) 0);
                        string path = Encoding.ASCII.GetString(pb, 0, n < 0 ? 260 : n);
                        string low = path.ToLowerInvariant();
                        int mode = (int) (Reg(Uc.REG_CX) & 0xFF);
                        fileIsState = false;
                        if (path.Length == 0) { Ret(12, 0); return; }
                        if (path.ToUpperInvariant().StartsWith("/NILESWAN/DYN/")) { Ret(4, 0); return; }
                        if (low.EndsWith(".dyn"))
                        {
                            if ((mode & 0x10) == 0 && dyn == null) { Ret(4, 0); return; }
                            // (written to at the state's keeping: dyn_save - kept nowhere)
                            file = (byte[]) (dyn ?? new byte[0]).Clone();
                        }
                        else if (low.EndsWith(".cfg"))
                        {
                            if ((mode & 0x02) != 0) file = new byte[0];
                            else if (cfg != null && low.EndsWith("/game.cfg")) file = cfg;
                            else { Ret(4, 0); return; }
                        }
                        else if (low.EndsWith("gbbezel.bin"))
                        {
                            if (bezel == null) { Ret(4, 0); return; }
                            file = bezel;
                        }
                        else if (low.EndsWith(".st0"))
                        {
                            if ((mode & 0x02) == 0) { Ret(4, 0); return; }
                            fileIsState = true;
                            stateFile = new List<byte>();
                            file = new byte[0];
                        }
                        else if (low.Length > 4 && low.Substring(low.Length - 4, 3) == ".pf") file = new byte[0];
                        else file = rom;
                        Put((ulong) ax + 0xA, BitConverter.GetBytes(file.Length));
                        filePos = 0;
                        Ret(0, 0);
                        return;
                    }
                case "f_read":
                    {
                        long sp = Reg(Uc.REG_SP);
                        int n = Mem16((ulong) sp + 4), brp = Mem16((ulong) sp + 6);
                        int k = Math.Max(0, Math.Min(n, file.Length - filePos));
                        var d = new byte[k];
                        Array.Copy(file, filePos, d, 0, k);
                        filePos += k;
                        if (k > 0) Put((ulong) Reg(Uc.REG_DX), d);
                        Put((ulong) brp, new byte[] { (byte) k, (byte) (k >> 8) });
                        Ret(0, 4);
                        return;
                    }
                case "f_write":
                    {
                        long sp = Reg(Uc.REG_SP);
                        int n = Mem16((ulong) sp + 4), bwp = Mem16((ulong) sp + 6);
                        if (fileIsState)
                        {
                            byte[] d = Mem((ulong) Reg(Uc.REG_DX), n);
                            while (stateFile.Count < filePos) stateFile.Add(0);
                            for (int i = 0; i < n; i++)
                            {
                                if (filePos + i < stateFile.Count) stateFile[filePos + i] = d[i];
                                else stateFile.Add(d[i]);
                            }
                        }
                        filePos += n;
                        Put((ulong) bwp, new byte[] { (byte) n, (byte) (n >> 8) });
                        Ret(0, 4);
                        return;
                    }
                case "f_lseek":
                    filePos = (int) (Reg(Uc.REG_DX) | Reg(Uc.REG_CX) << 16);
                    Ret(0, 0);
                    return;
                case "f_stat":
                    Ret(4, 0);
                    return;
                case "f_close":
                    if (fileIsState)
                    {
                        // (what the image is made of: the state's file and the PSRAM as it is now)
                        State = stateFile.ToArray();
                        Psram = new byte[PsBanks * 0x10000];
                        Marshal.Copy(psram, Psram, 0, Psram.Length);
                        done = true;
                        Uc.uc_emu_stop(uc);
                        return;
                    }
                    Ret(0, 0);
                    return;
                case "fail":
                    {
                        byte[] m = Mem((ulong) ((Reg(Uc.REG_DX) << 4) + ax), 24);
                        int n = Array.IndexOf(m, (byte) 0);
                        fail = string.Format("the plugin stopped: {0} {1:X4}", Encoding.ASCII.GetString(m, 0, n < 0 ? 24 : n), Reg(Uc.REG_CX) & 0xFFFF);
                        Uc.uc_emu_stop(uc);
                        return;
                    }
                default:
                    Ret(0, 0);      // (f_mount, f_truncate)
                    return;
            }
        }
        IntPtr MemPtr(ulong addr)
        {
            int seg = (int) (addr >> 16) & 0x1F, off = (int) (addr & 0xFFFF);
            if (seg == 0 || seg == 16) return iram + off;
            if (seg < 4) return win[seg] + off;
            return lin[seg & 15] + off;
        }

        bool Irq(int n)
        {
            long fl = Reg(Uc.REG_EFLAGS);
            if ((fl & 0x200) == 0) return false;
            int vec = ((ports[0xB0] & 0xF8) + n) * 4;
            int ip = Mem16((ulong) vec), cs = Mem16((ulong) vec + 2);
            long sp = (Reg(Uc.REG_SP) - 6) & 0xFFFF;
            long ss = Reg(Uc.REG_SS) << 4;
            long oip = Reg(Uc.REG_IP), ocs = Reg(Uc.REG_CS);
            Put((ulong) (ss + sp), new byte[] { (byte) oip, (byte) (oip >> 8), (byte) ocs, (byte) (ocs >> 8), (byte) fl, (byte) (fl >> 8) });
            SetReg(Uc.REG_SP, sp);
            SetReg(Uc.REG_EFLAGS, fl & ~0x300L);
            SetReg(Uc.REG_CS, cs); SetReg(Uc.REG_IP, ip);
            halted = false;
            return true;
        }

        public void Run()
        {
            Check(Uc.uc_open(4, 2, out uc), "Unicorn");
            Check(Uc.uc_mem_map_ptr(uc, 0, (UIntPtr) 0x10000, 7, iram), "map");
            Check(Uc.uc_mem_map_ptr(uc, 0x100000, (UIntPtr) 0x10000, 7, iram), "map");
            LinMap();
            foreach (var s in elf.Load) Put(s.Key, s.Value);
            // (the path the menu leaves: every SRAM bank's E0h)
            byte[] path = Encoding.ASCII.GetBytes("/GAME.GB\0");
            for (int b = 0; b < 8; b++) Marshal.Copy(path, 0, sram + b * 0x10000 + 0xE0, path.Length);
            ports[0xA0] = 0x86;
            Remap();
            inCb = OnIn; outCb = OnOut; codeCb = OnCode;
            IntPtr hh;
            Check(Uc.uc_hook_add(uc, out hh, Uc.HOOK_INSN, Marshal.GetFunctionPointerForDelegate(inCb), IntPtr.Zero, 1, 0, Uc.INS_IN), "hook");
            Check(Uc.uc_hook_add(uc, out hh, Uc.HOOK_INSN, Marshal.GetFunctionPointerForDelegate(outCb), IntPtr.Zero, 1, 0, Uc.INS_OUT), "hook");
            Check(Uc.uc_hook_add(uc, out hh, Uc.HOOK_CODE, Marshal.GetFunctionPointerForDelegate(codeCb), IntPtr.Zero, 1, 0, 0), "hook");
            foreach (string n in new[] { "f_mount", "f_open", "f_read", "f_write", "f_close", "f_stat", "f_lseek", "f_truncate", "fail", "gb_emulate" })
                if (elf.Syms.ContainsKey(n)) hooks[elf.Syms[n]] = n;
            foreach (string n in new[] { "gb_emulate", "st_req", "f_open", "f_read", "f_close" })
                if (!elf.Syms.ContainsKey(n)) throw new Exception("the .elf has no " + n + " (not a gbswan build with GB2WSC?)");
            SetReg(Uc.REG_CS, 0xF000); SetReg(Uc.REG_IP, elf.Entry - 0xF0000);
            SetReg(Uc.REG_SS, 0); SetReg(Uc.REG_SP, 0x4000);
            long guard = 0;
            while (fail == null && !done)
            {
                if ((++guard & 0x3FFF) == 0 && cancelled != null && cancelled()) throw new Exception("cancelled");
                if (frame > 400000) throw new Exception("the plugin never kept its state");
                if (!halted)
                {
                    ulong at = (ulong) ((Reg(Uc.REG_CS) << 4) + Reg(Uc.REG_IP));
                    lastHlt = false;
                    int e = Uc.uc_emu_start(uc, at, 0xFFFFFFFF, 0, (UIntPtr) LineInsns);
                    if (done || fail != null) break;
                    if (e != 0)
                        throw new Exception(string.Format("the plugin's run stopped: {0} at {1:X4}:{2:X4}", Marshal.PtrToStringAnsi(Uc.uc_strerror(e)),
                            Reg(Uc.REG_CS), Reg(Uc.REG_IP)));
                    ulong now = (ulong) ((Reg(Uc.REG_CS) << 4) + Reg(Uc.REG_IP));
                    // (Unicorn stops after a HLT: wait for an interrupt)
                    if (lastHlt && ((now - 1) & 0xFFFFF) == (lastAddr & 0xFFFFF)) halted = true;
                }
                line = (line + 1) % (ports[0x16] != 0 ? ports[0x16] + 1 : 159);
                if (line == 144) { pend |= 0x40; frame++; }
                if (line == ports[3]) pend |= 0x10;
                int en = pend & ports[0xB2];
                for (int n = 7; n >= 0; n--)
                    if ((en >> n & 1) != 0) { Irq(n); break; }
            }
            if (fail != null) throw new Exception(fail);
            GC.KeepAlive(inCb); GC.KeepAlive(outCb); GC.KeepAlive(codeCb);
        }
    }

    // tools/gb_scan.py's static walk, its three tiers
    public static class FullScan
    {
        static readonly int[] Len = MakeLen();
        static int[] MakeLen()
        {
            var t = new int[256];
            for (int i = 0; i < 256; i++) t[i] = 1;
            foreach (int o in new int[] { 0x06, 0x0E, 0x16, 0x1E, 0x26, 0x2E, 0x36, 0x3E, 0x18, 0x20, 0x28, 0x30, 0x38,
                0xC6, 0xCE, 0xD6, 0xDE, 0xE6, 0xEE, 0xF6, 0xFE, 0xE0, 0xF0, 0xE8, 0xF8, 0xCB, 0x10 }) t[o] = 2;
            foreach (int o in new int[] { 0x01, 0x11, 0x21, 0x31, 0x08, 0xC2, 0xC3, 0xCA, 0xD2, 0xDA, 0xC4, 0xCC, 0xCD, 0xD4, 0xDC,
                0xEA, 0xFA }) t[o] = 3;
            return t;
        }
        static bool Illegal(int op)
        {
            switch (op)
            {
                case 0xD3: case 0xDB: case 0xDD: case 0xE3: case 0xE4: case 0xEB: case 0xEC: case 0xED: case 0xF4: case 0xFC: case 0xFD:
                    return true;
            }
            return false;
        }
        static bool In(int op, params int[] set) { return Array.IndexOf(set, op) >= 0; }

        sealed class Rom
        {
            public byte[] d; public int banks;
            public int At(int bank, int pc)
            {
                int a = pc < 0x4000 ? pc : pc < 0x8000 ? bank * 0x4000 + pc - 0x4000 : -1;
                return a >= 0 && a < d.Length ? d[a] : -1;
            }
        }
        static long K(int pc, int b) { return (long) b << 16 | (uint) pc; }

        // does the routine at t (bank 0) write A to 2000h-3FFFh before its first RET?
        static bool Switcher(Rom rom, int t)
        {
            int hl = -1;
            for (int n = 0; n < 16; n++)
            {
                int op = rom.At(0, t);
                if (op < 0 || Illegal(op) || t >= 0x4000) return false;
                int ln = Len[op];
                int nn = Math.Max(0, rom.At(0, t + 1)) | Math.Max(0, rom.At(0, t + 2)) << 8;
                if (op == 0xEA && nn >= 0x2000 && nn < 0x4000) return true;
                if (op == 0x21) hl = nn;
                if (op == 0x77 && hl >= 0x2000 && hl < 0x4000) return true;
                if (In(op, 0xC9, 0xD9, 0xC3, 0x18, 0xE9) || (op & 0xC7) == 0xC7) return false;
                t += ln;
            }
            return false;
        }

        static List<long> Walk(Rom rom, List<long> roots, HashSet<long> ends)
        {
            var starts = new List<long>();
            var seen = new HashSet<long>();
            var todo = new LongQueue();
            foreach (long r in roots) { seen.Add(r); starts.Add(r); todo.Enqueue(r); }
            Action<int, int> add = (pc, bank) =>
            {
                if (pc >= 0x8000) return;
                int b = pc < 0x4000 ? 0 : bank;
                if (b <= 0 && pc >= 0x4000) return;
                if (b >= rom.banks) return;
                if (seen.Add(K(pc, b))) { starts.Add(K(pc, b)); todo.Enqueue(K(pc, b)); }
            };
            while (todo.Count > 0)
            {
                long k = todo.Dequeue();
                int pc = (int) (k & 0xFFFF), bank = (int) (k >> 16);
                int a = -1, hl = -1, cur = bank;
                for (int n = 0; n < 4096; n++)
                {
                    int op = rom.At(bank, pc);
                    if (op < 0 || Illegal(op)) break;
                    int ln = Len[op];
                    int b1 = ln > 1 ? rom.At(bank, pc + 1) : 0, b2 = ln > 2 ? rom.At(bank, pc + 2) : 0;
                    if (b1 < 0 || b2 < 0) break;
                    int nn = b1 | b2 << 8, nxt = pc + ln;
                    if (op == 0x3E) a = b1;
                    else if (op == 0xAF) a = 0;
                    else if (op == 0x21) hl = nn;
                    else if (op == 0xEA && nn >= 0x2000 && nn < 0x4000 && a >= 0) cur = a != 0 ? Math.Max(1, a & 0x7F) : 1;
                    else if (op == 0x77 && hl >= 0x2000 && hl < 0x4000 && a >= 0) cur = Math.Max(1, a & 0x7F);
                    else if (op == 0x36 && hl >= 0x2000 && hl < 0x4000) cur = Math.Max(1, b1 & 0x7F);
                    else
                    {
                        if (In(op, 0x3C, 0x3D, 0x0A, 0x1A, 0x2A, 0x3A, 0x7E, 0xF0, 0xFA, 0xF2, 0xF1, 0x1F, 0x17, 0x0F, 0x07, 0x2F, 0x27)
                            || (op >= 0x78 && op <= 0x7F) || (op >= 0x80 && op < 0xB8) || In(op, 0xC6, 0xCE, 0xD6, 0xDE, 0xE6, 0xEE, 0xF6))
                            a = -1;
                        if (In(op, 0x22, 0x2A, 0x32, 0x3A, 0x23, 0x2B, 0x29, 0x09, 0x19, 0x39, 0xE1, 0xF8, 0x2C, 0x2D, 0x24, 0x25, 0x2E, 0x26)
                            || (op >= 0x60 && op <= 0x6F))
                            hl = -1;
                        if (op == 0xCB && (b1 & 7) == 7) a = -1;
                    }
                    if (In(op, 0xC3, 0xCD, 0xC2, 0xCA, 0xD2, 0xDA, 0xC4, 0xCC, 0xD4, 0xDC))
                    {
                        int tb = nn >= 0x4000 && pc >= 0x4000 && cur == bank ? bank : cur;
                        if (nn >= 0x4000 && pc < 0x4000 && cur == 0) tb = -1;
                        add(nn, tb);
                        if (op == 0xC3) { ends.Add(K(nxt, bank)); break; }
                        add(nxt, bank);
                        if (In(op, 0xCD, 0xC4, 0xCC, 0xD4, 0xDC))
                        {
                            if (nn < 0x4000 && a >= 0 && Switcher(rom, nn)) cur = Math.Max(1, a & 0x7F);
                            a = -1; hl = -1;
                        }
                    }
                    else if (In(op, 0x18, 0x20, 0x28, 0x30, 0x38))
                    {
                        add((nxt + (b1 > 127 ? b1 - 256 : b1)) & 0xFFFF, bank);
                        if (op == 0x18) { ends.Add(K(nxt, bank)); break; }
                        add(nxt, bank);
                    }
                    else if ((op & 0xC7) == 0xC7) { add(op & 0x38, 0); add(nxt, bank); a = -1; hl = -1; }
                    else if (In(op, 0xC9, 0xD9, 0xE9)) { ends.Add(K(nxt, bank)); break; }
                    else if (In(op, 0xC0, 0xC8, 0xD0, 0xD8, 0x76, 0x10)) add(nxt, bank);
                    else if (op == 0xFB)
                    {
                        int o2 = rom.At(bank, nxt);
                        if (o2 >= 0 && !Illegal(o2)) add(nxt + Len[o2], bank);
                    }
                    pc = nxt;
                    if (pc >= 0x8000 || (pc == 0x4000 && bank == 0)) break;
                }
            }
            return starts;
        }

        // the blocks (pc | key << 16), the likelier first: by tier, bank 0's, then the others
        public static List<uint> Blocks(byte[] data, int tiers)
        {
            var rom = new Rom { d = data, banks = Math.Max(2, (data.Length + 0x3FFF) >> 14) };
            var roots = new List<long> { K(0x100, 0), K(0x40, 0), K(0x48, 0), K(0x50, 0), K(0x58, 0), K(0x60, 0) };
            // (the banks a 16-bit value is found in, as two bytes anywhere: a bit each, 256 banks)
            var words = new byte[65536 * 32];
            for (int i = 0; i < data.Length - 1; i++)
            {
                int w = data[i] | data[i + 1] << 8, b = (i >> 14) & 255;
                words[w * 32 + (b >> 3)] |= (byte) (1 << (b & 7));
            }
            Func<int, int, bool> pointed = (pc, b) =>
            {
                if (pc < 0x4000)
                {
                    for (int i = 0; i < 32; i++) if (words[pc * 32 + i] != 0) return true;
                    return false;
                }
                return (words[pc * 32] & 1) != 0 || (b < 256 && (words[pc * 32 + (b >> 3)] >> (b & 7) & 1) != 0);
            };
            var tier = new Dictionary<long, int>();
            var rootSet = new HashSet<long>(roots);
            List<long> found;
            bool rawDone = false;
            int stage = 0;
            for (;;)
            {
                var ends = new HashSet<long>();
                found = Walk(rom, roots, ends);
                foreach (long x in found) if (!tier.ContainsKey(x)) tier[x] = stage;
                var fs = new HashSet<long>(found);
                var fresh = new List<long>();
                foreach (long e in ends)
                {
                    int pc = (int) (e & 0xFFFF), b = (int) (e >> 16);
                    if (pc < 0x8000 && !fs.Contains(e) && !rootSet.Contains(e) && pointed(pc, b)) fresh.Add(e);
                }
                fresh.Sort();
                if (fresh.Count > 0) stage = Math.Max(stage, 1);
                if (fresh.Count == 0 && !rawDone)
                {
                    rawDone = true;
                    stage = 2;
                    var d = data;
                    for (int i = 0; i < d.Length - 3; i++)
                    {
                        int o = d[i];
                        int j = i + (o == 0xC9 || o == 0xD9 ? 1 : o == 0xC3 ? 3 : o == 0x18 ? 2 : 0);
                        if (j == i || (j >> 14) != (i >> 14)) continue;
                        int b = j >> 14;
                        int pc = b == 0 ? j : 0x4000 + (j & 0x3FFF);
                        long key = K(pc, b);
                        if (fs.Contains(key) || rootSet.Contains(key)) continue;
                        if (!pointed(pc, b)) continue;
                        int k = pc;
                        bool ok = true;
                        for (int n = 0; n < 4; n++)
                        {
                            int q = rom.At(b, k);
                            if (q < 0 || Illegal(q) || q == 0xFF) { ok = false; break; }
                            k += Len[q];
                        }
                        if (ok) fresh.Add(key);
                    }
                }
                if (fresh.Count == 0) break;
                foreach (long e in fresh) if (rootSet.Add(e)) roots.Add(e);
            }
            var list = new List<long>();
            var once = new HashSet<long>();
            foreach (long x in found) if (once.Add(x) && tier[x] <= tiers) list.Add(x);
            list.Sort((x, y) =>
            {
                int c = tier[x].CompareTo(tier[y]);
                if (c != 0) return c;
                int px = (int) (x & 0xFFFF), py = (int) (y & 0xFFFF);
                c = (px >= 0x4000).CompareTo(py >= 0x4000);
                if (c != 0) return c;
                c = (x >> 16).CompareTo(y >> 16);
                return c != 0 ? c : px.CompareTo(py);
            });
            var res = new List<uint>();
            foreach (long x in list)
            {
                int pc = (int) (x & 0xFFFF), b = (int) (x >> 16);
                res.Add((uint) (pc | ((pc >= 0x4000 ? b : 0) + 1) << 16));
            }
            return res;
        }
    }

    public static class Gb2WscBuilder
    {
        // 1.p and the patch of SwanShellDX's gbswan series it is of
        public const string Version = "1.p502";
        static readonly int[] RomSizes = { 2, 4, 8, 16, 32, 48, 64, 96, 128, 256, 512, 1024 };
        const int LinBanks = 10;
        // (patch 494) Big: an image for a game of 4 MiB, gbcswan's. The
        // plugin is started with 8 MiB in view and makes them 16 (the ROM
        // banks' mask FFh): its own region is port C0h's Fh (banks
        // F0h-FFh), the game is from PSRAM bank 20h and the state's banks
        // are 80h and 83h. The file is 6 or 8 MiB, loaded by the menu at
        // the end of the PSRAM's first 8 MiB: the bank numbers here are
        // the PSRAM's (a file of 6 MiB begins at bank 20h, with the game).
        // (patch 502) What a game's build sets for itself - this, Gbc and its
        // sizes, BigSize, BankSize, dynHints - is by thread: the window
        // builds several games at a time ("jobs"), each from its start to
        // its end in one thread, and these were shared. A game of 2 MiB
        // started while one of 4 MiB was being built made that one's
        // layout the small one's ("the game is too big for an image of
        // 4 MiB": Gio's Shantae beside Wario Land 3), and a game's plan or
        // hints could be another's. (An initial value here is the first
        // thread's alone: Run sets them all.)
        [ThreadStatic] static bool Big;
        const int BigSpace = 128;
        static int Home { get { return Big ? 15 : 7; } }
        static int RomAt { get { return Big ? 0x20 : 0; } }
        static int StBank { get { return Big ? 0x80 : 0x40; } }
        // (a region with its own banks in the file itself: nothing of it copied at the start)
        static bool InFile(int c, int size)
        {
            if (!Big) return c * 16 + 4 < size;
            return c * 16 + 4 >= BigSpace - size && c * 16 + 15 < BigSpace - 3;
        }
        // (gbswan's; gbcswan's - Run: its routines at a segment's start are
        // 1D00h bytes and its blocks longer)
        [ThreadStatic] static int SegRoom = 0xF000 - 0x1700, Block = 140, Block0 = 100, Block0Min = 84;
        // (gbcswan: the image's state has PSRAM banks 40h and 43h too, two
        // sections more, and a region's bank nDh is its copy of the
        // frame's lists - tools/gb2wsc.py, EXTRA)
        [ThreadStatic] static bool Gbc;
        static int Extra { get { return Gbc ? 2 : 0; } }

        public static string UnicornVersion() { return Uc.Version(); }

        static string BuildDate(byte[] d)
        {
            // "Mmm dd yyyyhh:mm:ss" (the plugin's __DATE__ __TIME__)
            for (int i = 0; i + 19 <= d.Length; i++)
            {
                if (d[i] < 'A' || d[i] > 'Z' || d[i + 3] != ' ' || d[i + 6] != ' ' || d[i + 13] != ':' || d[i + 16] != ':') continue;
                bool ok = d[i + 1] >= 'a' && d[i + 1] <= 'z' && d[i + 2] >= 'a' && d[i + 2] <= 'z' && (d[i + 4] == ' ' || (d[i + 4] >= '0' && d[i + 4] <= '9'));
                foreach (int k in new[] { 5, 7, 8, 9, 10, 11, 12, 14, 15, 17, 18 })
                    if (d[i + k] < '0' || d[i + k] > '9') ok = false;
                if (ok) return Encoding.ASCII.GetString(d, i, 19);
            }
            return null;
        }
        static int Find(byte[] d, byte[] p, out int count)
        {
            int first = -1;
            count = 0;
            for (int i = 0; i + p.Length <= d.Length; i++)
            {
                int k = 0;
                while (k < p.Length && d[i + k] == p[k]) k++;
                if (k == p.Length) { if (first < 0) first = i; count++; }
            }
            return first;
        }
        static int Pow2(int x)
        {
            foreach (int v in RomSizes) if (v >= x && (v & (v - 1)) == 0) return v <= 64 ? v : -1;
            return -1;
        }
        const int ImgBanks = 64, SecsMax = 16;
        [ThreadStatic] static int BigSize;     // (BuildOptions.BigSize)
        // (patch 496) By key (the bank + 1): the bytes a block of that bank
        // took on average in the build before. A region holds bytes, not
        // blocks, and a bank's blocks can be three times another's (Mario
        // Tennis: 340 bytes each in the banks the game starts with, 127 in
        // its match's): dealt out by number, the first region left out
        // half of its seen blocks while others had room for the walk's.
        [ThreadStatic] static Dictionary<int, int> BankSize;
        // tools/gb2wsc.py, sections: where the image keeps what is copied
        // at its start, { the PSRAM bank it is loaded at (the file's own
        // bank but for a big image), segment or PSRAM bank, banks }
        static List<int[]> Sections(int romBanks, int size, List<int> regs, int k)
        {
            int space = Big ? BigSpace : size;
            var used = new bool[space];
            for (int i = 0; i < space - size; i++) used[i] = true;     // (below the file)
            for (int i = RomAt; i < RomAt + romBanks && i < space; i++) used[i] = true;
            for (int i = space - 3; i < space; i++) used[i] = true;
            var want = new List<int[]> { new[] { 4, LinBanks } };
            if (Gbc) { want.Add(new[] { StBank, 1 }); want.Add(new[] { StBank + 3, 1 }); }
            foreach (int c in regs)
            {
                if (c == Home) continue;
                // (its own banks: the table, the code after the first area's k segments)
                if (InFile(c, size))
                {
                    used[c * 16 + 4] = true; for (int i = c * 16 + 5 + k; i < c * 16 + 12; i++) used[i] = true;
                    if (Gbc) used[c * 16 + 0xD] = true;
                }
                else { want.Add(new[] { c * 16 + 4, 1 }); want.Add(new[] { c * 16 + 5 + k, 7 - k }); }
            }
            // (patch 459: the banks the plugin fills in the regions inside the
            // image when it makes them whole - the first area's k segments,
            // C000h, the plugin's code - are taken last: what is kept there
            // has to be copied out before, and the regions above are copied
            // only when wanted)
            var fill = new bool[space];
            foreach (int c in regs)
            {
                if (c == Home || !InFile(c, size)) continue;
                for (int s = 5; s < 5 + k; s++) fill[c * 16 + s] = true;
                fill[c * 16 + 0xC] = true; fill[c * 16 + 0xE] = true; fill[c * 16 + 0xF] = true;
            }
            var room = new List<int>();
            for (int b = 0; b < space; b++) if (!used[b] && !fill[b]) room.Add(b);
            for (int b = 0; b < space; b++) if (!used[b] && fill[b]) room.Add(b);
            var secs = new List<int[]>();
            int at = 0;
            foreach (int[] w in want)
            {
                int to = w[0], cnt = w[1];
                while (cnt > 0)
                {
                    if (at >= room.Count) return null;
                    int n = 1;
                    while (n < cnt && at + n < room.Count && room[at + n] == room[at] + n) n++;
                    secs.Add(new[] { room[at], to, n });
                    at += n; to += n; cnt -= n;
                }
            }
            return secs.Count <= SecsMax ? secs : null;
        }
        static uint Marker(int hi, int n) { return (uint) (0xFFFF | (hi | n) << 16); }

        sealed class Plan { public List<uint> List; public List<int> Regs = new List<int>(); public int Size, Lost, K, N0, Cap0; public bool KHeld; }

        // tools/gb2wsc.py, regions_plan
        static Plan MakePlan(List<uint> rom0, List<KeyValuePair<int, List<uint>>> banks, int romBanks, double fill, int force, List<uint> given, int prio, int kMin, int core, int n0Max)
        {
            var p = new Plan();
            var order = new Dictionary<uint, int>();
            for (int i = 0; i < given.Count; i++) order[given[i]] = i;
            var flat = new List<uint>(rom0);
            foreach (var kv in banks) flat.AddRange(kv.Value);
            int perSeg = (int) (SegRoom * fill) / Block;
            if (force == 0 && flat.Count <= 7 * perSeg)
            {
                p.List = flat;
                p.Size = Big ? 96 : Pow2(romBanks + LinBanks + 3 + Extra);
                if (p.Size < 0) throw new Exception("the game is too big for an image of 4 MiB");
                return p;
            }
            // The first area's segments (every region's: k of the seven):
            // as many as all its blocks take, five at most. That area is
            // in view whatever the bank - the game's own routines for
            // everything: a block of it left out is the interpreter's all
            // through the game (Super Mario Land 2 with two segments: 590
            // of its 1,925 blocks in, 100,000 instructions interpreted in
            // 600 frames of the first level). Its blocks from the highest
            // address down: each then ends where the next one, already
            // there, starts, and none is translated twice (about 120
            // bytes a block so; kMin: one more, after a build that still
            // left some out). The segments are counted for the blocks
            // the run, the played lists and the walk's first two tiers
            // gave (the first `core` given): the raw ROM's tier finds a
            // start every few bytes of what is data (ZAS: 6,160 starts in
            // the first area's 16 KiB) and is taken, in its order, while
            // there is room - n0Max: fewer, after a build that left some
            // of those taken out, which from the highest address down
            // would be the lowest, the game's start.
            // (patch 496) ... but not at the cost of the blocks the game
            // was seen to run (the run's and the played ones: the first
            // `prio` given). Every segment the first area takes is one
            // less in each region for the second area's blocks, and what
            // the image has not is translated as the game runs, in one
            // segment that holds some 350 blocks and is emptied when
            // full. Mario Tennis: 6,701 blocks seen, 958 of them in one
            // bank; with the whole walk the first area took four or five
            // segments, a region held 765 or 510 blocks, 2,147 of the
            // seen ones were left out and a match emptied the segment
            // over and over (18 frames a second on the console). So: as
            // few segments, down to what the first area's seen blocks
            // take, as leave the regions room for the second area's seen
            // blocks; and the banks dealt out over the regions by their
            // seen blocks (below), not by the walk's.
            int top = prio > 0 ? Math.Min(prio, core) : core;
            int per0 = (int) (SegRoom * fill) / Block0, core0 = 0, top0 = 0, top2 = 0;
            foreach (uint e in rom0) { if (order[e] < core) core0++; if (order[e] < top) top0++; }
            foreach (var kv in banks) foreach (uint e in kv.Value) if (order[e] < top) top2++;
            int k = Math.Min(5, Math.Max(1, (core0 + per0 - 1) / per0)), kTop = Math.Min(5, Math.Max(1, (top0 + per0 - 1) / per0));
            // (the regions there can be at most: the plugin's own, those
            // inside the file, three above it - eight for a big image)
            int rEst = Big ? 8 : 4;
            if (!Big) for (int c = 1; c <= 3; c++) if (c * 16 + 4 >= romBanks) rEst++;
            int kWalk = k;
            while (k > kTop && (long) rEst * (7 - k) * perSeg < top2) k--;
            p.KHeld = k < kWalk;    // (Run: no segment more for the walk's blocks alone)
            k = Math.Min(5, Math.Max(k, kMin));
            int n0 = Math.Min(rom0.Count, k * ((int) (SegRoom * fill) / Block0Min));
            if (n0Max > 0) n0 = Math.Min(n0, n0Max);
            int all0 = rom0.Count;
            rom0 = rom0.GetRange(0, n0);
            // The regions there can be, in an image of 4 MiB (PSRAM banks
            // 0-3Fh, the plugin's own region at 70h-7Fh). Inside the image
            // first: port C0h 1 to 3, banks n4h-nBh of the file itself
            // above the game - the builder's banks written where they
            // are, nothing copied at the start. Then above it, C0h 4 to
            // 6, as many as the file has room to keep (their own banks,
            // copied up at the start).
            int size = ImgBanks;
            var cands = new List<int>();
            if (Big)
            {
                // (patch 494) A game of 4 MiB: the file 6 MiB if the
                // regions it has room for hold the blocks that count (the
                // run's and the played ones: the first `prio` given,
                // patch 496 - the walk's are taken while there is room),
                // 8 MiB if not.
                // In the file: C0h 6 (banks 64h-6Fh), and 1 (14h-1Fh) in
                // a file of 8 MiB, which begins at bank 0. Above it: 8,
                // Ah to Dh, and 9 when there is no 1 - the plugin tells
                // the regions apart by the low three bits of C0h's value
                // (drc_lz.ok), and its own, Fh, has 7. As many of those
                // as the file has room to keep.
                int own0 = (7 - k) * perSeg, need = 1, cur0 = 0;
                foreach (var kv in banks)
                {
                    int w = 0;
                    foreach (uint e in kv.Value) if (order[e] < top) w++;
                    if (cur0 > 0 && cur0 + w > own0) { need++; cur0 = 0; }
                    cur0 += w;
                }
                if (force != 0) need = force;
                foreach (int sz in new[] { 96, BigSpace })
                {
                    if (BigSize > ImgBanks && sz != BigSize) continue;
                    // (a game of 4 MiB: 6, and 1 in a file of 8 MiB; a
                    // smaller game made big, -bigsize: 5, 4 and so on too,
                    // where the game is not)
                    var low = new List<int>();
                    int bits = 1 << 7;
                    foreach (int c in new[] { 6, 5, 4, 3, 2, 1 })
                        if (InFile(c, sz) && (c * 16 + 15 < RomAt || c * 16 + 4 >= RomAt + romBanks)) { low.Add(c); bits |= 1 << (c & 7); }
                    var high = new List<int>();
                    foreach (int c in new[] { 8, 10, 11, 12, 13, 9, 14 })
                        if ((bits >> (c & 7) & 1) == 0) { high.Add(c); bits |= 1 << (c & 7); }
                    List<int> got = null;
                    for (int nh = Math.Min(high.Count, 7 - low.Count); nh >= 0 && got == null; nh--)
                    {
                        var t = new List<int>(low);
                        t.AddRange(high.GetRange(0, nh));
                        t.Add(Home);
                        if (Sections(romBanks, sz, t, k) != null) got = t.GetRange(0, t.Count - 1);
                    }
                    if (got == null) continue;
                    cands = got; size = sz;
                    if (cands.Count + 1 >= need) break;
                }
                if (size == ImgBanks) throw new Exception("no room for the regions");
            }
            else
            {
            if (romBanks + LinBanks + 3 + Extra > size) throw new Exception("the game is too big for an image of 4 MiB");
            for (int c = 1; c <= 3; c++) if (c * 16 + 4 >= romBanks) cands.Add(c);
            int nLow = cands.Count;
            for (int nh = 3; nh >= 0; nh--)
            {
                var t = new List<int>(cands.GetRange(0, nLow));
                for (int c = 4; c < 4 + nh; c++) t.Add(c);
                t.Add(Home);
                if (Sections(romBanks, size, t, k) != null) { cands = t.GetRange(0, t.Count - 1); break; }
                if (nh == 0) throw new Exception("no room for the regions");
            }
            }
            var regs = new List<int>(cands);
            regs.Add(Home);
            int nReg = regs.Count;
            if (force != 0)
            {
                nReg = Math.Min(force, nReg);
                regs = cands.GetRange(0, nReg - 1);
                regs.Add(Home);
            }
            rom0.Sort((x, y) => (x >> 16) != (y >> 16) ? (x >> 16).CompareTo(y >> 16) : (y & 0xFFFF).CompareTo(x & 0xFFFF));
            int own = (7 - k) * perSeg;
            var groups = new List<List<uint>>();
            if (force != 0)
            {
                for (int i = 0; i < nReg; i++) groups.Add(new List<uint>());
                for (int i = 0; i < banks.Count; i++) groups[i % nReg].AddRange(banks[i].Value);
            }
            else
            {
                var cur = new List<uint>();
                foreach (var kv in banks)
                {
                    if (cur.Count > 0 && cur.Count + kv.Value.Count > own) { groups.Add(cur); cur = new List<uint>(); }
                    cur.AddRange(kv.Value);
                }
                if (cur.Count > 0) groups.Add(cur);
                if (groups.Count > nReg)
                {
                    // (more than the regions hold: the banks still in the
                    // order they first come - the run's, so banks used one
                    // after the other are in one region and the region
                    // changes less often - cut into as many runs as there
                    // are regions, each with its share of the blocks that
                    // count (the first `core` given); in each region the
                    // blocks in the order they were given, so that what is
                    // left out is the last)
                    // (patch 496: first by the blocks that count, the
                    // walk's first two tiers with them, as before - that
                    // spreads the walk's blocks too; if a region then has
                    // more seen blocks than it holds, by the seen ones
                    // alone - and by BankSize, the bytes their code took
                    // in the build before, once that is known)
                    for (int mode = BankSize != null ? 1 : 0; mode < 2; mode++)
                    {
                        int lim = mode == 0 ? core : top;
                        var wt = new List<long>();
                        var seen = new List<long>();
                        long total = 0, acc = 0;
                        foreach (var kv in banks)
                        {
                            long w = 0, sn = 0;
                            foreach (uint e in kv.Value) { if (order[e] < lim) w++; if (order[e] < top) sn++; }
                            if (w == 0) w = 1;
                            int bs;
                            if (mode == 1 && BankSize != null) w *= BankSize.TryGetValue(kv.Key, out bs) ? bs : Block;
                            wt.Add(w); seen.Add(sn); total += w;
                        }
                        groups = new List<List<uint>>();
                        var gSeen = new long[nReg];
                        for (int i = 0; i < nReg; i++) groups.Add(new List<uint>());
                        int gi = 0;
                        for (int i = 0; i < banks.Count; i++)
                        {
                            while (gi < nReg - 1 && (2 * acc + wt[i]) * nReg > 2 * total * (gi + 1)) gi++;
                            groups[gi].AddRange(banks[i].Value);
                            gSeen[gi] += seen[i];
                            acc += wt[i];
                        }
                        bool fits = true;
                        foreach (long g in gSeen) if (g > own) fits = false;
                        if (fits) break;
                    }
                    groups.RemoveAll(g => g.Count == 0);
                    foreach (var g in groups) g.Sort((x, y) => order[x].CompareTo(order[y]));
                }
            }
            p.Lost = all0 - n0;
            p.K = k; p.N0 = n0; p.Cap0 = (int) (SegRoom * fill) / Block0Min;
            for (int i = 0; i < groups.Count; i++) p.Lost += i < nReg ? Math.Max(0, groups[i].Count - own) : groups[i].Count;
            p.List = new List<uint> { Marker(0xFD00, 5 + k) };
            p.List.AddRange(rom0);
            if (groups.Count < nReg) { regs = regs.GetRange(0, groups.Count - 1); regs.Add(Home); }     // (fewer: those inside the image first)
            // (patch 459: the banks that come first are the plugin's own
            // region's - the one whole from the start, with nothing to wait
            // for; its blocks still last in the list: the builder makes the
            // other regions from its table while that has the first area's
            // blocks only)
            int nPair = Math.Min(regs.Count, groups.Count);
            for (int i = 1; i <= nPair; i++)
            {
                int j = i < nPair ? i : 0;
                p.List.Add(Marker(0xFE00, j == 0 ? Home : regs[j - 1]));
                // (patch 497) The walk's blocks only up to what the region
                // is reckoned to hold, not until it is full: the image
                // goes on after a region's blocks with the code of its
                // banks it has not, as the game runs it (gbcswan,
                // gb_drc.c, translate), and wants the room more than the
                // walk's last tier does. The seen ones all, as before.
                var g = groups[j];
                int seenN = 0;
                foreach (uint e in g) if (order[e] < top) seenN++;
                int keep = Math.Max(seenN, own);
                if (Gbc && g.Count > keep)
                {
                    g.Sort((x, y) => order[x].CompareTo(order[y]));
                    g = g.GetRange(0, keep);
                }
                p.List.AddRange(g);
            }
            p.Regs = regs;
            p.Size = size;
            return p;
        }

        static IEnumerable<uint> ReadDyn(string path)
        {
            byte[] b = File.ReadAllBytes(path);
            if (b.Length < 4 || b[0] != 'G' || b[1] != 'D' || b[2] != 'Y' || (b[3] != '1' && b[3] != 'A' && b[3] != 'M')) throw new Exception(Path.GetFileName(path) + ": not a gbswan .dyn");
            // (gbcswan's "GDYM": played with the work RAM's banks mapped; a
            // list's own FFFFh, FB0nh, as tools/gb_scan.py --elf writes it)
            if (b[3] == 'M') dynHints |= 4;
            for (int i = 4; i + 4 <= b.Length; i += 4)
            {
                if (b[i] == 0xFF && b[i + 1] == 0xFF && b[i + 3] == 0xFB) { dynHints |= b[i + 2] & 0x1C; continue; }
                if (b[i] == 0xFF && b[i + 1] == 0xFF && b[i + 3] >= 0xFC) continue;    // (an older list's markers)
                yield return (uint) (b[i] | b[i + 1] << 8 | b[i + 2] << 16 | b[i + 3] << 24);
            }
        }
        [ThreadStatic] static int dynHints;
        static byte[] DynBytes(char kind, List<uint> l)
        {
            var b = new byte[4 + l.Count * 4];
            b[0] = (byte) 'G'; b[1] = (byte) 'D'; b[2] = (byte) 'Y'; b[3] = (byte) kind;
            for (int i = 0; i < l.Count; i++)
            {
                b[4 + i * 4] = (byte) l[i]; b[5 + i * 4] = (byte) (l[i] >> 8); b[6 + i * 4] = (byte) (l[i] >> 16); b[7 + i * 4] = (byte) (l[i] >> 24);
            }
            return b;
        }

        public static BuildResult Build(string romPath, string outPath, BuildOptions o, Func<bool> cancelled, Action<string> note)
        {
            var res = new BuildResult { Rom = romPath, Out = outPath };
            try
            {
                Run(romPath, outPath, o, cancelled, note ?? (s => { }), res);
            }
            catch (DllNotFoundException)
            {
                res.Error = "unicorn.dll not found beside the program (64-bit, Unicorn 2)";
            }
            catch (Exception e)
            {
                res.Error = e.Message;
            }
            return res;
        }

        static void Run(string romPath, string outPath, BuildOptions o, Func<bool> cancelled, Action<string> note, BuildResult res)
        {
            byte[] plugin = File.ReadAllBytes(o.Plugin), elf = File.ReadAllBytes(o.Elf), rom = File.ReadAllBytes(romPath);
            string why = GbMachine.Check(rom);
            if (why != null) throw new Exception(why);
            // (gbcswan's .elf has the Color's maps: tools/gb2wsc.py's test)
            Gbc = new Elf(elf).Syms.ContainsKey("gbv_map88");
            if (rom[0x143] == 0xC0 && !Gbc) throw new Exception("for the Game Boy Color only: gbswan does not run it (give gbcswan's .elf and PLUG_GBC.BIN)");
            if (Gbc) { SegRoom = 0xF000 - 0x1D00; Block = 180; Block0 = 130; Block0Min = 105; }
            else { SegRoom = 0xF000 - 0x1700; Block = 140; Block0 = 100; Block0Min = 84; }
            bool color = Gbc && (rom[0x143] & 0x80) != 0;
            byte[] cfg = o.Cfg;
            if (Gbc && cfg != null)
            {
                // (gbcswan's struct cfg: the console's screen is pad[3]; pad[2] is COLOR FIX)
                cfg = (byte[]) cfg.Clone();
                cfg[12] = cfg[11]; cfg[11] = 0;
            }
            string bd = BuildDate(plugin);
            if (bd == null || bd != BuildDate(elf)) throw new Exception("the .elf and the .BIN are not of the same build");
            // (patch 500: gbcswan's code may start in the upper half of the
            // lists' segment, D000:8010h - 163,824 bytes; gbswan's is two
            // banks, as before. The description, in that bank's first
            // bytes, is written before the plugin)
            if (plugin.Length > (Gbc ? 0x28000 - 16 : 0x20000)) throw new Exception(Gbc ? "the plugin is over 163,824 bytes" : "the plugin is over 128 KiB");
            byte[] tagOff = Encoding.ASCII.GetBytes("GB2WSC1-TAG:off"), tagOn = Encoding.ASCII.GetBytes("GB2WSC1-TAG:on\0");
            int cnt, tag = Find(plugin, tagOff, out cnt);
            if (cnt != 1) throw new Exception("no aot_tag in the plugin (a plugin before patch 444?)");
            plugin = (byte[]) plugin.Clone();
            Array.Copy(tagOn, 0, plugin, tag, tagOn.Length);
            string name = Path.GetFileNameWithoutExtension(romPath);

            // the blocks, once each, in their order
            var blocks = new List<uint>();
            var seen = new HashSet<uint>();
            Action<IEnumerable<uint>> take = l => { foreach (uint e in l) if ((e >> 16) != 0 && seen.Add(e)) blocks.Add(e); };
            int nPrio = 0;      // (the blocks that count most: the run's and the played ones; of lists given, the first's)
            int hints = o.Hints < 0 ? 0 : o.Hints;
            dynHints = 0;
            var oddSet = new HashSet<uint>();
            var acc = new Dictionary<uint, int[]>();
            int nCore = int.MaxValue;     // (the blocks before the raw ROM's tier)
            if (o.DynFiles != null)
            {
                foreach (string f in o.DynFiles) { take(ReadDyn(f)); if (nPrio == 0) nPrio = blocks.Count; }
                if (Gbc) hints |= dynHints;
            }
            else
            {
                var run = new List<uint>();
                long stackCart = 0, stackOther = 0, cartAcc = 0, frames = 0, stackWram = 0, dblFrames = 0;
                bool mapped = false;
                var speeds = new Dictionary<uint, int>();
                for (int pass = 0; pass < Math.Max(1, o.Passes); pass++)
                {
                    if (cancelled != null && cancelled()) throw new Exception("cancelled");
                    var g = new GbMachine(rom, color);
                    var rec = new BlockRecorder(g);
                    g.Rec = rec;
                    var keys = new KeyPattern(pass);
                    for (int f = 0; f < o.Frames; f++)
                    {
                        if ((f & 255) == 0 && cancelled != null && cancelled()) throw new Exception("cancelled");
                        g.SetKeys(keys.At(f));
                        g.RunFrame();
                        frames++;
                        if (g.Locked) break;
                    }
                    stackCart += g.StackCart; stackOther += g.StackOther; cartAcc += g.CartAccesses;
                    stackWram += g.StackWram; dblFrames += g.DblFrames;
                    if (g.WramMapped) mapped = true;
                    run.AddRange(rec.Order);
                    foreach (var kv in rec.Speeds) { int sp; speeds.TryGetValue(kv.Key, out sp); speeds[kv.Key] = sp | kv.Value; }
                    foreach (var kv in rec.Acc)
                    {
                        int[] n;
                        if (!acc.TryGetValue(kv.Key, out n)) { n = new int[4]; acc[kv.Key] = n; }
                        for (int i = 0; i < 4; i++) n[i] += kv.Value[i];
                    }
                }
                take(run);
                // (the plugin's own measure for the second: 3,000 accesses in 32 frames)
                if (o.Hints < 0) hints = (stackCart > stackOther ? 1 : 0) | (frames > 0 && (cartAcc - 2 * stackCart) * 32 >= 3000 * frames ? 2 : 0);
                // (gbcswan, the builder runs nothing: 4 the work RAM's banks
                // mapped, 8 most frames at the double speed, 16 the stack
                // in the mapped banks - GB-AOT.md, "The Color")
                if (color && o.Hints < 0)
                    hints |= (mapped ? 4 : 0) | (dblFrames * 2 > frames ? 8 : 0) | (mapped && stackWram * 2 > stackCart + stackOther ? 16 : 0);
                // (the blocks the run entered at the speed the image is not
                // for: given again with bit 14 in the key, after their own
                // entry - the builder translates them for that speed)
                if (color)
                {
                    int other = (hints & 8) != 0 ? 1 : 2;
                    foreach (var kv in speeds) if ((kv.Value & other) != 0) oddSet.Add(kv.Key);
                }
                int nRun = blocks.Count;
                string beside = Path.Combine(Path.GetDirectoryName(Path.GetFullPath(romPath)), name + ".dyn");
                if (o.UseOld && File.Exists(beside))
                {
                    try { take(ReadDyn(beside)); if (Gbc && o.Hints < 0) hints |= dynHints & 4; } catch (Exception) { }
                }
                int nOld = blocks.Count - nRun;
                nPrio = blocks.Count;
                if (o.Tiers >= 0) take(FullScan.Blocks(rom, Math.Min(o.Tiers, 1)));
                nCore = blocks.Count;
                var stat = o.Tiers >= 0 ? FullScan.Blocks(rom, o.Tiers) : new List<uint>();
                take(stat);
                note(string.Format("{0}: {1} blocks (run {2}, played {3}, static {4}){5}", name, blocks.Count, nRun, nOld, blocks.Count - nRun - nOld,
                    ((hints & 3) == 0 ? "" : ", the cartridge's RAM: " + ((hints & 1) != 0 ? "the stack" : "") + ((hints & 3) == 3 ? ", " : "") + ((hints & 2) != 0 ? "through pointers" : ""))
                    + ((hints & 0x1C) == 0 ? "" : ", the Color:" + ((hints & 8) != 0 ? " double speed" : "") + ((hints & 4) != 0 ? " work RAM banks mapped" : "") + ((hints & 16) != 0 ? " with the stack" : ""))));
                if (o.ListsDir != null)
                {
                    Directory.CreateDirectory(o.ListsDir);
                    File.WriteAllBytes(Path.Combine(o.ListsDir, name + ".all.dyn"), DynBytes('1', blocks));
                    File.WriteAllBytes(Path.Combine(o.ListsDir, name + ".prio.dyn"), DynBytes('1', blocks.GetRange(0, nPrio)));
                    File.WriteAllBytes(Path.Combine(o.ListsDir, name + ".static.dyn"), DynBytes('1', stat));
                }
            }

            int romBanks = (rom.Length + 0xFFFF) >> 16;
            // (a game the image of 4 MiB has no room for: gbcswan's big image, patch 494)
            // (-bigsize: any Color game's image in that layout - more regions than an image of 4 MiB has room for)
            BigSize = o.BigSize;
            BankSize = null;
            bool canBig = Gbc && new Elf(elf).Syms.ContainsKey("drc_aot_cls");
            Big = canBig && (BigSize > ImgBanks || romBanks + LinBanks + 3 + Extra > ImgBanks);
            var rom0 = new List<uint>();
            var banks = new List<KeyValuePair<int, List<uint>>>();
            var byKey = new Dictionary<int, List<uint>>();
            int rom0Core = 0;       // (the first area's seen blocks: MakePlan's top0)
            for (int bi = 0; bi < blocks.Count; bi++)
            {
                uint e = blocks[bi];
                if ((e & 0xFFFF) < 0x4000) { rom0.Add(e); if (bi < (nPrio > 0 ? Math.Min(nPrio, nCore) : nCore)) rom0Core++; continue; }
                int key = (int) (e >> 16);
                List<uint> l;
                if (!byKey.TryGetValue(key, out l)) { l = new List<uint>(); byKey[key] = l; banks.Add(new KeyValuePair<int, List<uint>>(key, l)); }
                l.Add(e);
            }
            byte[] bezel = o.Bezel != null && File.Exists(o.Bezel) ? File.ReadAllBytes(o.Bezel) : null;
            double fill = o.Fill;
            Plan plan = null;
            byte[] ps = null, st = null;
            var doneSet = new HashSet<uint>();
            int kMin = 0, n0Max = 0, again0 = 0;
            // (patch 502) An image of 4 MiB that leaves out more than one in
            // fifty of the blocks seen (Mario Tennis: 1,589 of 6,701, and
            // 18 frames a second in a match) is made again in the big
            // layout, which has more regions: Gio had to know which game
            // wants it and choose 6 MiB by hand. The big one is kept if it
            // leaves out fewer, the first one otherwise.
            Plan plan4 = null;
            byte[] ps4 = null, st4 = null;
            int done4 = 0, out4 = 0;
            for (;;)
            {
            fill = o.Fill; kMin = 0; n0Max = 0; again0 = 0; BankSize = null;
            for (int attempt = 0; attempt < 8; attempt++)
            {
                plan = MakePlan(rom0, banks, romBanks, fill, o.Regions, blocks, nPrio, kMin, nCore, n0Max);
                // (FFFFh, FB00h + what the run saw of the cartridge's RAM)
                if (hints != 0) plan.List.Insert(0, Marker(0xFB00, hints));
                // (the list twice, FFFFh FC00h between: the plugin's second
                // pass writes the exits joined - GB-AOT.md, milestone 4.1)
                // A plugin from before patch 449 has no second pass and would
                // take the second list for more blocks: it gets the list once)
                if (oddSet.Count > 0)
                {
                    var l2 = new List<uint>(plan.List.Count + oddSet.Count);
                    foreach (uint e in plan.List)
                    {
                        l2.Add(e);
                        if ((e & 0xFFFF) != 0xFFFF && oddSet.Contains(e)) l2.Add(e | 0x40000000u);
                    }
                    plan.List = l2;
                }
                var twice = new List<uint>();
                // (where the run's reads and writes through HL, BC and DE
                // went, two times in three or more: FFFFh F9nnh, the
                // instructions that went to n - 1 the first ROM area, 2
                // the second, 3 D000h-DFFFh - then FFFFh F900h. Before
                // the blocks, once, for a plugin that reads it: gb_drc.c,
                // aot_cls)
                if (acc.Count > 0 && new Elf(elf).Syms.ContainsKey("drc_aot_cls"))
                {
                    for (int c = 1; c <= 3; c++)
                    {
                        var of = new List<uint>();
                        foreach (var kv in acc)
                        {
                            int[] n = kv.Value;
                            if (n[c] * 3 >= (n[0] + n[1] + n[2] + n[3]) * 2) of.Add(kv.Key);
                        }
                        if (of.Count == 0) continue;
                        of.Sort();
                        twice.Add(Marker(0xF900, c));
                        twice.AddRange(of);
                    }
                    if (twice.Count > 0) twice.Add(Marker(0xF900, 0));
                }
                twice.AddRange(plan.List);
                if (new Elf(elf).Syms.ContainsKey("drc_aot_moved"))
                {
                    twice.Add(Marker(0xFC00, 0));
                    twice.AddRange(plan.List);
                }
                using (var b = new Builder(elf, rom, DynBytes('A', twice), cfg, bezel, cancelled, Big))
                {
                    b.Run();
                    ps = b.Psram; st = b.State;
                }
                // (each region's table, bank n4h: 8192 places of pc, key, off, seg)
                doneSet.Clear();
                var tabs = new List<int> { Home };
                foreach (int c in plan.Regs) if (c != Home) tabs.Add(c);
                foreach (int c in tabs)
                {
                    int t = (c * 16 + 4) << 16;
                    for (int i = 0; i < 0x10000; i += 8)
                        if ((ps[t + i + 2] | ps[t + i + 3]) != 0)
                            doneSet.Add((uint) (ps[t + i] | ps[t + i + 1] << 8 | ps[t + i + 2] << 16 | ps[t + i + 3] << 24));
                }
                int have = 0;
                foreach (uint e in blocks) if (doneSet.Contains(e)) have++;
                res.Done = have;
                res.Seen = Math.Min(nPrio, blocks.Count); res.SeenOut = 0;
                // (not the blocks at 3FFDh-3FFFh: the interpreter's)
                for (int i = 0; i < res.Seen; i++)
                    if (!doneSet.Contains(blocks[i]) && ((blocks[i] & 0xFFFF) < 0x3FFD || (blocks[i] & 0xFFFF) >= 0x4000)) res.SeenOut++;
                int lost = blocks.Count - have;
                int lost0 = 0, core0 = rom0Core;
                // (not the blocks at 3FFDh-3FFFh: the builder leaves them to the interpreter)
                for (int i = 0; i < plan.N0; i++) if ((rom0[i] & 0xFFFF) < 0x3FFD && !doneSet.Contains(rom0[i])) lost0++;
                if (plan.Regs.Count != 0 && lost0 > 0 && again0 < 3)
                {
                    // (the first area's blocks that were given did not all
                    // go in: a segment more for it if those are the ones
                    // that count, else fewer of the raw ROM's)
                    again0++;
                    if (plan.K < 5 && (plan.N0 <= core0 || (!plan.KHeld && rom0.Count <= (plan.K + 1) * plan.Cap0))) kMin = plan.K + 1;
                    else n0Max = Math.Max(1, plan.N0 - lost0 - 8);
                    note(string.Format("{0}: {1} blocks of the first area left out: again, {2}", name, lost0,
                        kMin > plan.K ? kMin + " segments for it" : n0Max + " of them given"));
                    continue;
                }
                // (patch 496) Seen blocks of the second area left out: the
                // banks dealt out over the regions again, once, by the
                // bytes their blocks took in this build
                if (plan.Regs.Count != 0 && BankSize == null)
                {
                    int seenLost = 0;
                    for (int i = 0; i < nPrio && i < blocks.Count; i++)
                        if ((blocks[i] & 0xFFFF) >= 0x4000 && !doneSet.Contains(blocks[i])) seenLost++;
                    if (seenLost * 50 > nPrio)
                    {
                        var bsum = new Dictionary<int, long[]>();
                        foreach (int c in tabs)
                        {
                            int t = (c * 16 + 4) << 16;
                            var ent = new List<long>();
                            for (int i = 0; i < 0x10000; i += 8)
                            {
                                int pc = ps[t + i] | ps[t + i + 1] << 8, key = ps[t + i + 2] | ps[t + i + 3] << 8;
                                int off = ps[t + i + 4] | ps[t + i + 5] << 8, seg = ps[t + i + 6] | ps[t + i + 7] << 8;
                                if (key == 0 || pc < 0x4000 || pc >= 0x8000 || seg < (5 + plan.K) << 12 || seg >= 0xC000) continue;
                                ent.Add((long) seg << 32 | (long) off << 16 | (uint) key);
                            }
                            ent.Sort();
                            for (int i = 0; i + 1 < ent.Count; i++)
                            {
                                if (ent[i] >> 32 != ent[i + 1] >> 32) continue;
                                int key = (int) (ent[i] & 0xFFFF);
                                long[] a;
                                if (!bsum.TryGetValue(key, out a)) { a = new long[2]; bsum[key] = a; }
                                a[0] += ((ent[i + 1] >> 16) & 0xFFFF) - ((ent[i] >> 16) & 0xFFFF); a[1]++;
                            }
                        }
                        BankSize = new Dictionary<int, int>();
                        foreach (var kv in bsum) BankSize[kv.Key] = (int) Math.Max(16, kv.Value[0] / kv.Value[1]);
                        note(string.Format("{0}: {1} blocks seen in the run or played left out: the banks dealt out again, by their code's size", name, seenLost));
                        continue;
                    }
                }
                if (plan.Regs.Count == 0 || lost <= plan.Lost + blocks.Count / 20 || fill <= 0.55) break;
                fill -= 0.15;
                note(string.Format("{0}: {1} blocks left out: the regions again, {2}% full", name, lost, (int) (fill * 100)));
            }
            if (st == null || st.Length < 16 || st[0] != 'G' || st[1] != 'B' || st[2] != 'S' || st[3] != 'T') throw new Exception("no state was kept");
            if (plan4 != null)
            {
                if (res.SeenOut >= out4)
                {
                    note(string.Format("{0}: {1} left out of the big one: no fewer, the image of 4 MiB kept", name, res.SeenOut));
                    Big = false; BigSize = 0; plan = plan4; ps = ps4; st = st4; res.Done = done4; res.SeenOut = out4;
                }
                break;
            }
            if (Big || !canBig || BigSize != 0 || res.SeenOut * 50 <= res.Seen) break;
            note(string.Format("{0}: {1} of the {2} blocks seen in the run or played left out of an image of 4 MiB: again, as one of 6 MiB", name, res.SeenOut, res.Seen));
            plan4 = plan; ps4 = ps; st4 = st; done4 = res.Done; out4 = res.SeenOut;
            // (6 MiB, not the size the plan would choose for all the regions
            // there can be: Mario Tennis left to it is 8 MiB with 91 left
            // out, and 6 MiB leaves out as few)
            Big = true; BigSize = 96;
            }

            int nb = plan.Size;
            // (lo: the PSRAM bank the file's first is loaded at - a big image of 6 MiB: 20h)
            int lo = Big ? BigSpace - nb : 0;
            var img = new byte[nb << 16];
            for (int i = 0; i < img.Length; i++) img[i] = 0xFF;
            Array.Copy(rom, 0, img, (RomAt - lo) << 16, rom.Length);
            // (a region's table and its own code: banks n4h-nBh; a region
            // inside the image has them where they are, with no section)
            var secs = new List<byte>();
            var sl = Sections(romBanks, nb, plan.Regs, plan.K);
            if (sl == null) throw new Exception("the image has no room for its sections");
            int nsec = sl.Count;
            foreach (int[] e in sl)
            {
                int src = e[1] < 0x10 ? Home * 16 + e[1] : e[1];
                Array.Copy(ps, src << 16, img, (e[0] - lo) << 16, e[2] << 16);
                secs.AddRange(new byte[] { (byte) e[0], (byte) e[1], (byte) e[2] });
            }
            foreach (int c in plan.Regs)
                if (c != Home && InFile(c, nb))
                {
                    Array.Copy(ps, (c * 16 + 4) << 16, img, (c * 16 + 4 - lo) << 16, 1 << 16);
                    Array.Copy(ps, (c * 16 + 5 + plan.K) << 16, img, (c * 16 + 5 + plan.K - lo) << 16, (7 - plan.K) << 16);
                }
            var desc = new List<byte>(Encoding.ASCII.GetBytes("GB2WSC1\0"));
            for (int i = 0; i < 16; i++) desc.Add(st[i]);
            desc.AddRange(BitConverter.GetBytes(rom.Length));
            desc.Add((byte) nsec);
            desc.AddRange(secs);
            desc.CopyTo(img, (nb - 3) << 16);
            // (the game's name for the image's files on the card, patch
            // 479: "N" at FFh, the name at 100h of the description's bank -
            // /NILESWAN/STATES/<name>.st0 and .pf0-.pf9. Plain ASCII, what
            // a FAT name cannot have made "_")
            // (patch 498) The image's own mark, the two bytes before the
            // name's 'N': the plugin puts it into the head of the states
            // this image keeps on the card (gb_main.c, state_head), so
            // that another image of the same game - other lists, another
            // size: its regions and blocks elsewhere - does not take them
            // for its own. From the regions and their tables: the same
            // image made again has the same.
            {
                uint id = 2166136261;
                var idRegs = new List<int>(plan.Regs);
                if (!idRegs.Contains(Home)) idRegs.Add(Home);
                foreach (int c in idRegs)
                {
                    id = (id ^ (uint) c) * 16777619;
                    int t = (c * 16 + 4) << 16;
                    for (int i = 0; i < 0x10000; i++) id = (id ^ ps[t + i]) * 16777619;
                }
                id ^= id >> 16;
                if ((id & 0xFFFF) == 0) id = 1;
                img[((nb - 3) << 16) + 0xFD] = (byte) id;
                img[((nb - 3) << 16) + 0xFE] = (byte) (id >> 8);
            }
            {
                var nm = new StringBuilder();
                foreach (char c in name)
                    nm.Append(c < 0x20 || c > 0x7E || "\\/:*?\"<>|".IndexOf(c) >= 0 ? '_' : c);
                string n = nm.ToString().Trim();
                if (n.Length > 90) n = n.Substring(0, 90);
                if (n.Length > 0)
                {
                    img[((nb - 3) << 16) + 0xFF] = (byte) 'N';
                    Encoding.ASCII.GetBytes(n).CopyTo(img, ((nb - 3) << 16) + 0x100);
                }
            }
            Array.Copy(plugin, 0, img, img.Length - plugin.Length, plugin.Length);
            // the footer: this image's size, SRAM for a game with a battery, the checksum
            bool batt = Array.IndexOf(new byte[] { 0x03, 0x06, 0x09, 0x0D, 0x0F, 0x10, 0x13, 0x1B, 0x1E, 0x22, 0xFF }, rom[0x147]) >= 0;
            int f0 = img.Length - 16;
            img[f0 + 10] = (byte) Array.IndexOf(RomSizes, nb);
            img[f0 + 11] = (byte) (batt ? 0x02 : 0x00);
            int sum = 0;
            for (int i = 0; i < img.Length - 2; i++) sum += img[i];
            img[img.Length - 2] = (byte) sum; img[img.Length - 1] = (byte) (sum >> 8);
            string dir = Path.GetDirectoryName(outPath);
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
            File.WriteAllBytes(outPath, img);
            res.Given = blocks.Count;
            res.SizeKb = img.Length >> 10;
            res.RomKb = rom.Length >> 10;
            var sb = new StringBuilder();
            foreach (int c in plan.Regs) sb.Append(sb.Length > 0 ? " " : "").Append(c.ToString("X")).Append('h');
            res.Regions = sb.ToString();
        }
    }
}
