// GbDyn - the .dyn files of gbswan and gbcswan made without playing: the
// game run by a Game Boy (Color) of its own for some thousands of frames,
// its keys pressed by a fixed pattern, and the places the plugin's
// translator would start its blocks at written down in the order it would
// meet them. The plugin translates a .dyn's blocks when the game starts
// (src/ggswan/gb/ws/gb_drc.c, gbd_dyn_pre), so the game does not stop to
// translate them the first time it gets there.
//
// The machine: the SM83 as src/ggswan/gb/core/gb_cpu.c has it (every
// access to the bus a machine cycle), the cartridges of gb_cart.c (none,
// MBC1, MBC2, MBC3, MBC5), the timer, the LCD's timing (modes, LY, LYC,
// the STAT and vertical blank interrupts), the keys, the OAM DMA and the
// Color's registers (KEY1, VBK, HDMA, SVBK, the palettes). No picture and
// no sound: the program's path is what is wanted.
//
// The blocks: as gb_drc.c's scan_block cuts them. A block starts where the
// program goes by a jump, a call, a return, an RST or an interrupt; it
// ends after an instruction that ends one (op_inf's F_END), after one that
// may leave it (F_OUT) when it does (a conditional jump taken, a write that
// changed the ROM's bank), after the instruction after EI, at 40
// instructions or a cost of 90, and where a block already met starts.
// Only the ROM's (0000h-7FFFh) are written: its address and its key, the
// ROM bank in view there + 1.
//
// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace GbDyn
{
    // The window's choices, kept from one run of the program to the next
    // in a text file beside the .exe (GbDyn.cfg, Gb2Wsc.cfg: name=value a
    // line). Read when the window is made, written when it closes and
    // when a run starts. A folder that cannot be written: nothing kept,
    // nothing said. GB2WSC uses it too.
    sealed class ToolSettings
    {
        readonly List<KeyValuePair<string, System.Windows.Forms.Control>> items = new List<KeyValuePair<string, System.Windows.Forms.Control>>();
        readonly System.Windows.Forms.Form form;
        readonly string path;
        public ToolSettings(System.Windows.Forms.Form f)
        {
            form = f;
            path = Path.ChangeExtension(System.Windows.Forms.Application.ExecutablePath, ".cfg");
        }
        public void Add(string name, System.Windows.Forms.Control c) { items.Add(new KeyValuePair<string, System.Windows.Forms.Control>(name, c)); }
        public void Load()
        {
            var v = new Dictionary<string, string>();
            try
            {
                foreach (string line in File.ReadAllLines(path, Encoding.UTF8))
                {
                    int eq = line.IndexOf('=');
                    if (eq > 0) v[line.Substring(0, eq)] = line.Substring(eq + 1);
                }
            }
            catch (Exception) { return; }
            string s;
            foreach (var kv in items)
            {
                if (!v.TryGetValue(kv.Key, out s)) continue;
                try
                {
                    var num = kv.Value as System.Windows.Forms.NumericUpDown;
                    var chk = kv.Value as System.Windows.Forms.CheckBox;
                    var cmb = kv.Value as System.Windows.Forms.ComboBox;
                    if (num != null) num.Value = Math.Max(num.Minimum, Math.Min(num.Maximum, decimal.Parse(s, System.Globalization.CultureInfo.InvariantCulture)));
                    else if (chk != null) chk.Checked = s == "1";
                    else if (cmb != null) { int n = int.Parse(s); if (n >= 0 && n < cmb.Items.Count) cmb.SelectedIndex = n; }
                    else kv.Value.Text = s;
                }
                catch (Exception) { }
            }
            if (v.TryGetValue("window", out s))
            {
                try
                {
                    string[] p = s.Split(new char[] { ',' });
                    int w = int.Parse(p[0]), h = int.Parse(p[1]);
                    if (w >= form.MinimumSize.Width && h >= form.MinimumSize.Height && w < 10000 && h < 10000) form.Size = new System.Drawing.Size(w, h);
                }
                catch (Exception) { }
            }
        }
        public void Save()
        {
            var sb = new StringBuilder();
            foreach (var kv in items)
            {
                var num = kv.Value as System.Windows.Forms.NumericUpDown;
                var chk = kv.Value as System.Windows.Forms.CheckBox;
                var cmb = kv.Value as System.Windows.Forms.ComboBox;
                string s = num != null ? num.Value.ToString(System.Globalization.CultureInfo.InvariantCulture)
                    : chk != null ? (chk.Checked ? "1" : "0") : cmb != null ? cmb.SelectedIndex.ToString() : kv.Value.Text.Replace("\r", "").Replace("\n", "");
                sb.Append(kv.Key).Append('=').Append(s).Append("\r\n");
            }
            var size = form.WindowState == System.Windows.Forms.FormWindowState.Normal ? form.Size : form.RestoreBounds.Size;
            sb.Append("window=").Append(size.Width).Append(',').Append(size.Height).Append("\r\n");
            try { File.WriteAllText(path, sb.ToString(), Encoding.UTF8); }
            catch (Exception) { }
        }
    }

    // First in, first out. Not System's Queue<T>: an .exe built by Mono
    // looks for that in mscorlib and Windows has it in System.dll.
    sealed class LongQueue
    {
        readonly List<long> l = new List<long>();
        int head;
        public int Count { get { return l.Count - head; } }
        public void Enqueue(long v) { l.Add(v); }
        public long Dequeue()
        {
            long v = l[head++];
            if (head > 4096 && head * 2 > l.Count) { l.RemoveRange(0, head); head = 0; }
            return v;
        }
    }

    public sealed class DynOptions
    {
        public int Frames = 6000;
        public int Passes = 3;          // runs with the key pattern shifted, their blocks after the first's
        public bool UseOld = true;      // the .dyn beside the ROM (played) first
        public bool Static = false;     // the static walk's blocks after the run's
        public int StaticMax = 1600;    // ... at most this many blocks in the file in all
        public int MaxBlocks = 0;       // blocks at most in the file (0: all): each one is translated at the start
    }

    public sealed class DynResult
    {
        public string Rom, Out, Error, Note, Hang, HangClue;
        public int Old, Run, Static, Total, HungPasses, Passes;
        public bool Color, Mapped, Refused, MapperSuspect;
        // what the batch's summary counts it as
        public string Kind
        {
            get
            {
                if (Error != null) return Refused ? "refused (the plugin would not run it)" : "failed";
                if (Hang == null) return "written";
                return MapperSuspect ? "written, the program went astray (mapper likely not the header's)" : "written, the program went astray";
            }
        }
        public override string ToString()
        {
            if (Error != null) return Path.GetFileName(Rom) + ": " + Error;
            string n = Hang;
            if (n != null && Passes > 1) n += string.Format(" ({0} of {1} passes went astray)", HungPasses, Passes);
            if (n != null && HangClue != null) n += "; " + HangClue;
            if (Note != null) n = n != null ? n + "; " + Note : Note;
            return string.Format("{0}: {1} blocks (played {2}, run {3}, static {4}){5}{6}", Path.GetFileName(Out), Total, Old, Run, Static,
                Mapped ? ", work RAM banks mapped (GDYM)" : "", n != null ? "; " + n : "");
        }
    }

    public static class DynCompiler
    {
        // 1.p and the patch of SwanShellDX's gbswan series it is of
        public const string Version = "1.p491";
        public static readonly string[] Extensions = { ".gb", ".gbc" };

        public static bool IsGame(string path)
        {
            string e = Path.GetExtension(path).ToLowerInvariant();
            return Array.IndexOf(Extensions, e) >= 0;
        }

        // the .dyn beside a ROM, as the plugin names it (the extension made "dyn")
        public static string DynName(string rom)
        {
            return Path.ChangeExtension(Path.GetFileName(rom), ".dyn");
        }

        static List<uint> ReadDyn(string path, out bool mapped)
        {
            mapped = false;
            var r = new List<uint>();
            if (!File.Exists(path)) return r;
            byte[] b = File.ReadAllBytes(path);
            if (b.Length < 4 || b[0] != 'G' || b[1] != 'D' || b[2] != 'Y' || (b[3] != '1' && b[3] != 'M')) return r;
            mapped = b[3] == 'M';
            for (int i = 4; i + 4 <= b.Length; i += 4)
                r.Add((uint) (b[i] | b[i + 1] << 8 | b[i + 2] << 16 | b[i + 3] << 24));
            return r;
        }

        // the batch's last lines: how many of each outcome
        public static string Summary(ICollection<DynResult> all, int leftOut)
        {
            var n = new SortedDictionary<string, int>(StringComparer.Ordinal);
            var refused = new SortedDictionary<string, int>(StringComparer.Ordinal);
            foreach (DynResult r in all)
            {
                string k = r.Kind;
                int c;
                n.TryGetValue(k, out c);
                n[k] = c + 1;
                if (r.Refused)
                {
                    // (the reason without its numbers: "cartridge type 22h (...)" as one)
                    string why = r.Error;
                    int i = why.IndexOf(": ");
                    if (i >= 0) why = why.Substring(i + 2);
                    i = why.IndexOf(" (it runs");
                    if (why.StartsWith("cartridge type")) why = i >= 0 ? why.Substring(0, i) : why;
                    else if (why.StartsWith("the file")) why = "file shorter than its header says";
                    else if (why.Contains("too short")) why = "too short for a Game Boy ROM";
                    else if (why.StartsWith("ROM size")) why = "ROM size not known";
                    else if (why.StartsWith("RAM size")) why = "RAM size not known";
                    refused.TryGetValue(why, out c);
                    refused[why] = c + 1;
                }
            }
            var sb = new StringBuilder();
            sb.AppendFormat("Summary: {0} games", all.Count + leftOut);
            foreach (var kv in n)
            {
                sb.AppendFormat("{0}  {1,5}  {2}", Environment.NewLine, kv.Value, kv.Key);
                if (kv.Key.StartsWith("refused"))
                    foreach (var rv in refused) sb.AppendFormat("{0}           {1,5}  {2}", Environment.NewLine, rv.Value, rv.Key);
            }
            if (leftOut > 0) sb.AppendFormat("{0}  {1,5}  left out (see above)", Environment.NewLine, leftOut);
            return sb.ToString();
        }

        // what the log says of a pass the program went astray in
        static void Hang(DynResult res, GbMachine g, int pass, int frame)
        {
            string at = g.LockBank >= 0 ? string.Format("{0:X2}:{1:X4}", g.LockBank, g.LockPc) : string.Format("{0:X4}", g.LockPc);
            res.Hang = string.Format("pass {0}: the program went astray at frame {1} (opcode {2:X2}h at {3}, which the SM83 has not; the plugin stops there too)",
                pass + 1, frame, g.LockOp, at);
            bool strong;
            string clue = g.Clue(out strong);
            res.MapperSuspect = strong;
            if (strong) res.HangClue = "the cartridge's mapper is likely not the header's (a bootleg's or a prototype's): " + clue;
            else if (clue.Length > 0) res.HangClue = "earlier: " + clue;
        }

        public static DynResult Compile(string romPath, string outPath, DynOptions o, Func<bool> cancelled)
        {
            var res = new DynResult();
            res.Rom = romPath;
            res.Out = outPath;
            byte[] rom;
            try { rom = File.ReadAllBytes(romPath); }
            catch (Exception e) { res.Error = e.Message; return res; }
            string why = GbMachine.Check(rom);
            if (why != null) { res.Error = why; res.Refused = true; return res; }
            string ext = Path.GetExtension(romPath).ToLowerInvariant();
            // (gbcswan runs a Color program in the Color's mode; gbswan, which
            // the menu gives .gb files to, a DMG one - and refuses one for the
            // Color only)
            bool color = (rom[0x143] & 0x80) != 0 && (ext != ".gb" || rom[0x143] == 0xC0);
            res.Color = color;

            var outList = new List<uint>();
            var have = new HashSet<uint>();
            bool mapped = false;
            if (o.UseOld)
            {
                bool m;
                string beside = Path.Combine(Path.GetDirectoryName(romPath), DynName(romPath));
                foreach (uint e in ReadDyn(beside, out m))
                    if ((e >> 16) != 0 && have.Add(e)) { outList.Add(e); res.Old++; }
                if (m && color) mapped = true;
            }
            res.Passes = Math.Max(1, o.Passes);
            for (int pass = 0; pass < res.Passes; pass++)
            {
                if (cancelled != null && cancelled()) { res.Error = "cancelled"; return res; }
                var g = new GbMachine(rom, color);
                var rec = new BlockRecorder(g);
                g.Rec = rec;
                KeyPattern keys = new KeyPattern(pass);
                for (int f = 0; f < o.Frames; f++)
                {
                    if ((f & 255) == 0 && cancelled != null && cancelled()) { res.Error = "cancelled"; return res; }
                    g.SetKeys(keys.At(f));
                    g.RunFrame();
                    if (g.Locked)
                    {
                        if (res.Hang == null) Hang(res, g, pass, f);
                        res.HungPasses++;
                        break;
                    }
                }
                foreach (uint e in rec.Order)
                    if (have.Add(e)) { outList.Add(e); res.Run++; }
                if (g.WramMapped) mapped = true;
            }
            if (o.Static)
            {
                foreach (uint e in StaticWalk.Blocks(rom))
                {
                    if (o.StaticMax > 0 && outList.Count >= o.StaticMax) break;
                    if (have.Add(e)) { outList.Add(e); res.Static++; }
                }
            }
            if (o.MaxBlocks > 0 && outList.Count > o.MaxBlocks)
            {
                // (the last ones out: the run's later passes, then its first's)
                int cut = outList.Count - o.MaxBlocks;
                outList.RemoveRange(o.MaxBlocks, cut);
                int fromStatic = Math.Min(cut, res.Static);
                res.Static -= fromStatic;
                res.Run -= Math.Min(cut - fromStatic, res.Run);
                res.Old = outList.Count - res.Run - res.Static;
            }
            res.Total = outList.Count;
            // (the plugins build "/NILESWAN/DYN/" + the name in a 128-byte buffer)
            if (14 + DynName(romPath).Length + 1 > 128)
                res.Note = (res.Note != null ? res.Note + "; " : "") + "name too long to be found in /NILESWAN/DYN (more than 113 characters with .dyn)";
            res.Mapped = mapped;
            var bytes = new byte[4 + outList.Count * 4];
            bytes[0] = (byte) 'G'; bytes[1] = (byte) 'D'; bytes[2] = (byte) 'Y'; bytes[3] = (byte) (mapped ? 'M' : '1');
            for (int i = 0; i < outList.Count; i++)
            {
                uint e = outList[i];
                bytes[4 + i * 4] = (byte) e; bytes[5 + i * 4] = (byte) (e >> 8);
                bytes[6 + i * 4] = (byte) (e >> 16); bytes[7 + i * 4] = (byte) (e >> 24);
            }
            string dir = Path.GetDirectoryName(outPath);
            if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
            File.WriteAllBytes(outPath, bytes);
            return res;
        }
    }

    // the keys pressed: as tools/gb_scan.py has the simulator press them -
    // START now and then, A and B, the pad's four ways - from frame 120, a
    // key held 23 to 53 frames. Another pass shifts the pattern.
    public sealed class KeyPattern
    {
        // (GB keys: right 1, left 2, up 4, down 8, A 10h, B 20h, select 40h, start 80h)
        static readonly byte[] Pat = { 0x80, 0, 0x10, 0, 0x04, 0x08, 0x10, 0, 0x01, 0x02, 0x20, 0, 0x10, 0x04, 0x01 };
        readonly List<int> at = new List<int>();
        readonly List<byte> val = new List<byte>();
        public KeyPattern(int pass)
        {
            if (pass == 0)
            {
                int f = 120, i = 0;
                while (at.Count < 100000)
                {
                    at.Add(f);
                    val.Add(Pat[i % Pat.Length]);
                    f += 23 + (i * 7) % 31;
                    i++;
                }
                return;
            }
            // the other passes: short taps chosen at random (a menu that
            // takes a key once a press, a name to enter), its seed the pass
            var rnd = new Random(pass * 7919);
            byte[] pick = { 0x10, 0x10, 0x10, 0x80, 0x20, 0x01, 0x02, 0x04, 0x08, 0x11, 0x12, 0x14, 0x18 };
            int t = 60 + pass * 13;
            while (at.Count < 100000)
            {
                at.Add(t);
                val.Add(pick[rnd.Next(pick.Length)]);
                t += 2 + rnd.Next(10);
                at.Add(t);
                val.Add(0);
                t += 3 + rnd.Next(25);
            }
        }
        int pos;
        byte cur;
        bool fixedStart { get { return at.Count > 0 && at[0] == 120; } }
        public byte At(int frame)
        {
            while (pos < at.Count && at[pos] <= frame) { cur = val[pos]; pos++; }
            // (START reaches the game 8 frames after it is pressed, as in the plugin)
            if (fixedStart && cur == 0x80 && pos > 0 && frame - at[pos - 1] < 8) return 0;
            return cur;
        }
    }

    // where blocks start, as the plugin's translator cuts them
    public sealed class BlockRecorder
    {
        // op_inf (src/ggswan/gb/ws/gb_drc.c): per opcode, the flags (F_END
        // 40h: ends the block, F_OUT 80h: may leave it) and the second byte
        // (bits 2-4: its cost - 2)
        static readonly byte[] Inf = {
            0x00,0x05, 0x00,0x2F, 0x80,0x49, 0x00,0x49, 0x03,0x45, 0x03,0x45, 0x00,0x6A, 0x07,0x05,
            0xC0,0x97, 0x06,0x49, 0x00,0x09, 0x00,0x49, 0x03,0x45, 0x03,0x45, 0x00,0x4A, 0x07,0x05,
            0xC0,0x86, 0x00,0x2F, 0x80,0x49, 0x00,0x49, 0x03,0x45, 0x03,0x45, 0x00,0x6A, 0x27,0x05,
            0xC0,0x0E, 0x06,0x49, 0x00,0x09, 0x00,0x49, 0x03,0x45, 0x03,0x45, 0x00,0x4A, 0x27,0x05,
            0x80,0x0A, 0x00,0x2F, 0x80,0x49, 0x00,0x49, 0x03,0x45, 0x03,0x45, 0x00,0x6A, 0x37,0x05,
            0x80,0x0A, 0x06,0x49, 0x00,0x49, 0x00,0x49, 0x03,0x45, 0x03,0x45, 0x00,0x4A, 0x02,0x05,
            0x80,0x0A, 0x00,0x0F, 0x80,0x49, 0x00,0x09, 0x83,0x4D, 0x83,0x4D, 0x80,0x4E, 0x06,0x05,
            0x80,0x0A, 0x06,0x49, 0x00,0x49, 0x00,0x09, 0x03,0x05, 0x03,0x05, 0x00,0x0A, 0x26,0x05,
            0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x49, 0x00,0x45,
            0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x49, 0x00,0x45,
            0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x49, 0x00,0x45,
            0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x49, 0x00,0x45,
            0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x49, 0x00,0x45,
            0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x45, 0x00,0x49, 0x00,0x45,
            0x80,0x49, 0x80,0x49, 0x80,0x49, 0x80,0x49, 0x80,0x49, 0x80,0x49, 0xC0,0xC5, 0x80,0x49,
            0x00,0x05, 0x00,0x05, 0x00,0x05, 0x00,0x05, 0x00,0x05, 0x00,0x05, 0x00,0x09, 0x00,0x05,
            0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x09, 0x07,0x05,
            0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x09, 0x27,0x05,
            0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x09, 0x07,0x05,
            0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x05, 0x27,0x09, 0x27,0x05,
            0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x09, 0x07,0x05,
            0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x09, 0x07,0x05,
            0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x09, 0x07,0x05,
            0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x05, 0x07,0x09, 0x07,0x05,
            0x80,0x09, 0x00,0x4D, 0x80,0x0F, 0xC0,0x13, 0x80,0x0F, 0x00,0x11, 0x07,0x0A, 0xC0,0x11,
            0x80,0x09, 0xC0,0x11, 0x80,0x0F, 0x07,0x66, 0x80,0x0F, 0xC0,0x1B, 0x27,0x0A, 0xC0,0x11,
            0x80,0x09, 0x00,0x4D, 0x80,0x0F, 0xC0,0x85, 0x80,0x0F, 0x00,0x11, 0x07,0x0A, 0xC0,0x11,
            0x80,0x09, 0xC0,0x11, 0x80,0x0F, 0xC0,0x85, 0x80,0x0F, 0xC0,0x85, 0x27,0x0A, 0xC0,0x11,
            0x80,0x0E, 0x00,0x4D, 0x80,0x09, 0xC0,0x85, 0xC0,0x85, 0x00,0x11, 0x07,0x0A, 0xC0,0x11,
            0x07,0x12, 0xC0,0x05, 0x80,0x13, 0xC0,0x85, 0xC0,0x85, 0xC0,0x85, 0x07,0x0A, 0xC0,0x11,
            0x00,0x2E, 0x07,0x0D, 0x00,0x09, 0x00,0x05, 0xC0,0x85, 0x38,0x11, 0x07,0x0A, 0xC0,0x11,
            0x07,0x4E, 0x00,0x09, 0x00,0x13, 0x00,0x25, 0xC0,0x85, 0xC0,0x85, 0x07,0x0A, 0xC0,0x11,
        };
        const int MAXI = 40, MAXCOST = 90;

        readonly GbMachine g;
        public readonly List<uint> Order = new List<uint>();
        readonly HashSet<uint> seen = new HashSet<uint>();
        // (the Color's speed a block was entered at: 1 normal, 2 double, 3
        // both - gbcswan's images have the blocks of both, Gb2WscCore.cs)
        public readonly Dictionary<uint, int> Speeds = new Dictionary<uint, int>();
        // (where each instruction of the ROM that reads or writes through
        // HL, BC or DE went, by times: 1 the first ROM area, 2 the second,
        // 3 D000h-DFFFh, 0 the rest. The plugin's builder runs nothing
        // and is told - gb_drc.c, aot_cls; Gb2WscCore.cs)
        public readonly Dictionary<uint, int[]> Acc = new Dictionary<uint, int[]>();
        public void Access(int pc, int hi)
        {
            int key = (pc < 0x4000 ? g.Rom0Bank : g.RomxBank) + 1;
            uint e = (uint) (pc | key << 16);
            int[] n;
            if (!Acc.TryGetValue(e, out n)) { n = new int[4]; Acc[e] = n; }
            n[hi < 0x40 ? 1 : hi < 0x80 ? 2 : hi >= 0xD0 && hi < 0xE0 ? 3 : 0]++;
        }
        // (the pair such an instruction goes through: 0 none, 1 HL, 2 BC, 3 DE)
        public static int Pointer(int op, int cb)
        {
            if (op == 0x0A) return 2;
            if (op == 0x1A) return 3;
            if (op == 0x76) return 0;
            if (op == 0x22 || op == 0x2A || op == 0x32 || op == 0x3A || op == 0x36) return 1;
            if (op >= 0x40 && op < 0xC0 && (op & 7) == 6) return 1;
            if (op >= 0x70 && op < 0x78) return 1;
            if (op == 0xCB && (cb & 7) == 6 && (cb >> 6) == 1) return 1;
            return 0;
        }
        // (a quick test for "a block starts here": a bit for each place of the ROM, by area)
        readonly byte[] bits;
        public bool Boundary = true;    // the next instruction starts a block
        int nIns, cost;
        bool eiArm;

        public BlockRecorder(GbMachine g)
        {
            this.g = g;
            bits = new byte[(g.RomBanks * 0x4000 * 2 + 7) >> 3];
        }

        int BitIndex(int pc)
        {
            return pc < 0x4000 ? (g.Rom0Bank << 14 | pc) : g.RomBanks * 0x4000 + (g.RomxBank << 14 | (pc & 0x3FFF));
        }
        bool Known(int pc)
        {
            int i = BitIndex(pc);
            return (bits[i >> 3] >> (i & 7) & 1) != 0;
        }
        void Note(int pc)
        {
            int key = (pc < 0x4000 ? g.Rom0Bank : g.RomxBank) + 1;
            uint e = (uint) (pc | key << 16);
            int sp; Speeds.TryGetValue(e, out sp);
            int now = g.Dbl ? 2 : 1;
            if ((sp & now) == 0) Speeds[e] = sp | now;
            if (!seen.Add(e)) return;
            int i = BitIndex(pc);
            bits[i >> 3] |= (byte) (1 << (i & 7));
            Order.Add(e);
        }

        // before an instruction: 1 if the next one starts a block (the
        // dispatcher's: an interrupt may be taken there)
        public bool Before(int pc)
        {
            bool rom = pc < 0x8000;
            bool start = Boundary || (rom && (nIns >= MAXI || cost >= MAXCOST));
            // (gb_asm.s, gbd_scan_fast: a block already there is looked for
            // from the block's seventh instruction)
            bool known = !start && rom && nIns >= 6 && Known(pc);
            if (start || known)
            {
                if (rom && start) Note(pc);
                nIns = 0;
                cost = 0;
                Boundary = false;
                return start;
            }
            return false;
        }
        // an interrupt taken: its vector starts a block
        public void Interrupt()
        {
            Boundary = true;
            eiArm = false;
        }
        // after an instruction
        public void After(int op, int cb, int pcBefore, int len, int pcAfter, bool mapChanged)
        {
            int m = Inf[op * 2 + 1];
            cost += ((m >> 2) & 7) + 2;
            nIns++;
            int f = Inf[op * 2];
            if (op == 0xCB) f = ((cb & 7) == 6 && (cb >> 6) != 1) ? 0x80 : 0;
            if (eiArm) { eiArm = false; Boundary = true; }
            if (op == 0xFB) eiArm = true;
            if ((f & 0x40) != 0) Boundary = true;
            else if ((f & 0x80) != 0 && (pcAfter != ((pcBefore + len) & 0xFFFF) || mapChanged)) Boundary = true;
        }
        public static int Len(int op)
        {
            return op == 0xCB ? 2 : (Inf[op * 2 + 1] & 3);
        }
    }

    public sealed class GbMachine
    {
        // ---- the cartridge ----
        readonly byte[] rom;
        public readonly int RomBanks;
        int mbc, ramBanks;
        bool hasRtc, ramFixed;
        readonly byte[] cram = new byte[0x20000];
        int bankLo = 1, bankHi, mbc1Mode, rtcSel;
        bool ramOn, rtcLatch;
        public int Rom0Bank, RomxBank, RamBank;
        readonly byte[] rtc = new byte[5], rtcLat = new byte[5];

        // ---- memory ----
        readonly bool cgb;
        readonly byte[] vram = new byte[0x4000];
        readonly byte[] wram = new byte[0x8000];
        readonly byte[] oam = new byte[0xA0];
        readonly byte[] io = new byte[0x80];
        readonly byte[] hram = new byte[0x7F];
        readonly byte[] bcp = new byte[64], ocp = new byte[64];
        byte ie;
        int vbk, svbk = 1;
        byte key1;
        bool dbl;
        public bool Dbl { get { return dbl; } }

        // ---- CPU ----
        byte a, f, b, c, d, e, h, l;
        ushort sp, pc;
        bool ime, eiDelay, halted, haltBug, stopped;
        public bool Locked;

        // ---- timer, serial, LCD ----
        ushort div;
        int tima;   // (0, or 1: overflowed, the reload next cycle)
        bool half;
        int serialLeft;
        bool lcdOn;
        int dot, line, offDots;
        bool statLine;
        bool frameDone;
        byte keys;
        // an HBlank DMA (done at once): while it would still be going
        bool hdmaOn;
        long hdmaFrame;
        int hdmaEnd;
        // the Color's work RAM banks: changes this frame, frames in a row with some (gbf_hw.c, gbc_wmap_check)
        int svbkN, wmapRun;
        public bool WramMapped;
        public long Frames;

        public BlockRecorder Rec;
        bool mapChanged;

        // why the plugin would not run it (gb_cart.c, gb_cart_header: the
        // same refusals), or null
        public static string Check(byte[] r)
        {
            if (r.Length < 0x8000) return string.Format("not run by the plugin: {0} bytes, too short for a Game Boy ROM (32 KiB at least)", r.Length);
            int type = r[0x147];
            switch (type)
            {
                case 0x00: case 0x08: case 0x09: case 0x01: case 0x02: case 0x03: case 0x05: case 0x06:
                case 0x11: case 0x12: case 0x0F: case 0x10: case 0x13:
                case 0x19: case 0x1A: case 0x1C: case 0x1D: case 0x1B: case 0x1E:
                    break;
                default:
                    string name = CartName(type);
                    return string.Format("not run by the plugin: cartridge type {0:X2}h{1} (only no mapper, MBC1, MBC2, MBC3 and MBC5 are)",
                        type, name != null ? " (" + name + ")" : " (unknown: a bootleg's, or not a Game Boy ROM)");
            }
            if (r[0x148] > 8) return string.Format("not run by the plugin: ROM size {0:X2}h in the header, not one it knows", r[0x148]);
            int want = (2 << r[0x148]) * 0x4000;
            if (r.Length < want)
                return string.Format("not run by the plugin: the file ({0} KiB) is shorter than its header says ({1} KiB): a bad dump, or a bootleg's header", r.Length >> 10, want >> 10);
            if (r[0x149] > 5) return string.Format("not run by the plugin: RAM size {0:X2}h in the header, not one it knows", r[0x149]);
            return null;
        }
        static string CartName(int type)
        {
            switch (type)
            {
                case 0x0B: case 0x0C: case 0x0D: return "MMM01";
                case 0x20: return "MBC6";
                case 0x22: return "MBC7, tilt sensor";
                case 0xFC: return "Pocket Camera";
                case 0xFD: return "Bandai TAMA5";
                case 0xFE: return "Hudson HuC3";
                case 0xFF: return "Hudson HuC1";
            }
            return null;
        }

        public GbMachine(byte[] rom, bool color)
        {
            this.rom = rom;
            cgb = color;
            int type = rom[0x147];
            switch (type)
            {
                case 0x00: case 0x08: case 0x09: mbc = 0; break;
                case 0x01: case 0x02: case 0x03: mbc = 1; break;
                case 0x05: case 0x06: mbc = 2; break;
                case 0x11: case 0x12: case 0x0F: case 0x10: case 0x13: mbc = 3; break;
                default: mbc = 5; break;
            }
            hasRtc = type == 0x0F || type == 0x10;
            RomBanks = 2 << rom[0x148];
            int[] ramSizes = { 0, 1, 1, 4, 16, 8 };
            ramBanks = mbc == 2 ? 0 : ramSizes[rom[0x149]];
            ramFixed = ramBanks == 0 && mbc != 0 && mbc != 2;
            if (ramFixed) ramBanks = 1;
            if (rom.Length > RomBanks * 0x4000) Clues |= ClueFileLonger;
            Map();

            a = 0x01; f = 0xB0; b = 0x00; c = 0x13; d = 0x00; e = 0xD8; h = 0x01; l = 0x4D;
            if (cgb)
            {
                a = 0x11; f = 0x80; b = 0; c = 0; d = 0xFF; e = 0x56; h = 0x00; l = 0x0D;
                for (int i = 0; i < 64; i++) bcp[i] = 0xFF;
            }
            sp = 0xFFFE;
            pc = 0x0100;
            div = 0xABC8;
            io[0x0F] = 0x01;
            io[0x00] = 0xCF;
            byte[] snd = { 0x80, 0xBF, 0xF3, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF,
                0x9F, 0xFF, 0xBF, 0xFF, 0xFF, 0x00, 0x00, 0xBF, 0x77, 0xF3, 0xF1 };
            Array.Copy(snd, 0, io, 0x10, snd.Length);
            io[0x46] = 0xFF;
            io[0x40] = 0x91;
            io[0x47] = 0xFC;
            io[0x48] = 0xFF;
            io[0x49] = 0xFF;
            lcdOn = true;
            line = 153;
            dot = 100 * 4;
        }

        void Map()
        {
            int mask = RomBanks - 1;
            int rmask = ramBanks > 0 ? ramBanks - 1 : 0;
            int r0 = Rom0Bank, rx = RomxBank;
            switch (mbc)
            {
                case 1:
                    Rom0Bank = mbc1Mode != 0 ? (bankHi << 5) & mask : 0;
                    RomxBank = (bankHi << 5 | (bankLo != 0 ? bankLo : 1)) & mask;
                    RamBank = mbc1Mode != 0 ? bankHi & rmask : 0;
                    break;
                case 2:
                    RomxBank = (bankLo != 0 ? bankLo : 1) & mask;
                    break;
                case 3:
                    RomxBank = (bankLo != 0 ? bankLo : 1) & mask;
                    RamBank = bankHi & rmask;
                    break;
                case 5:
                    RomxBank = ((mbc1Mode & 1) << 8 | bankLo) & mask;
                    RamBank = bankHi & rmask;
                    break;
                default:
                    RomxBank = 1 & mask;
                    break;
            }
            if (r0 != Rom0Bank || rx != RomxBank) mapChanged = true;
        }

        // ---- when the program goes astray ----
        // where the CPU met an opcode the SM83 has not (the plugin's gb_cpu.c
        // stops there too: gb.locked), and what the program did to the
        // cartridge that the header's mapper does not explain: clues of a
        // bootleg mapper (the plugin, like GbDyn, runs only the header's)
        public int LockOp = -1, LockPc, LockBank;
        public const int ClueBankBits = 1, ClueBankPast = 2, ClueNoRegister = 4, ClueFileLonger = 8;
        public int Clues;
        int clueVal = -1, clueAdr = -1, clueBank = -1;
        void Lock(int op)
        {
            Locked = true;
            LockOp = op;
            LockPc = (pc - 1) & 0xFFFF;
            LockBank = LockPc < 0x4000 ? Rom0Bank : LockPc < 0x8000 ? RomxBank : -1;
        }
        // what the cartridge's registers were asked that the header's mapper
        // does not do: strong (a bootleg's mapper, most likely) and weak (a
        // ROM bank past the header's size: a bootleg's too, or only the
        // program on a wrong path writing what it should not)
        public string Clue(out bool strong)
        {
            var l = new List<string>();
            string[] names = { "", "MBC1", "MBC2", "MBC3", "", "MBC5" };
            if ((Clues & ClueBankBits) != 0)
                l.Add(string.Format("ROM bank {0:X2}h written, more bits than the header's {1} has", clueVal, names[mbc]));
            if ((Clues & ClueNoRegister) != 0)
                l.Add(string.Format("writes at {0:X4}h, where the header's {1} has no register", clueAdr, names[mbc]));
            if ((Clues & ClueFileLonger) != 0)
                l.Add(string.Format("the file ({0} KiB) is longer than its header says ({1} KiB)", rom.Length >> 10, RomBanks * 16));
            strong = l.Count > 0;
            if ((Clues & ClueBankPast) != 0)
                l.Add(string.Format("ROM bank {0:X2}h asked for, past the header's {1} KiB", clueBank, RomBanks * 16));
            return string.Join("; ", l.ToArray());
        }
        // a write to the cartridge's registers: what it says of the mapper
        void CartClue(int adr, byte v)
        {
            int bank = -1;
            switch (mbc)
            {
                case 1:
                    if ((adr >> 13) == 1) { if ((v & 0xE0) != 0 && clueVal < 0) { Clues |= ClueBankBits; clueVal = v; } bank = v & 0x1F; }
                    break;
                case 2:
                    if (adr < 0x4000 && (adr & 0x100) != 0) bank = v & 15;
                    break;
                case 3:
                    if ((adr >> 13) == 1) { if ((v & 0x80) != 0 && clueVal < 0) { Clues |= ClueBankBits; clueVal = v; } bank = v & 0x7F; }
                    break;
                case 5:
                    if ((adr >> 12) == 2) bank = (mbc1Mode & 1) << 8 | v;
                    else if ((adr >> 12) == 3) bank = (v & 1) << 8 | bankLo;
                    else if (adr >= 0x6000 && clueAdr < 0) { Clues |= ClueNoRegister; clueAdr = adr; }
                    break;
            }
            if (bank >= RomBanks && clueBank < 0) { Clues |= ClueBankPast; clueBank = bank; }
        }

        void CartWrite(int adr, byte v)
        {
            CartClue(adr, v);
            switch (mbc)
            {
                case 1:
                    switch (adr >> 13)
                    {
                        case 0: ramOn = (v & 15) == 10; break;
                        case 1: bankLo = v & 0x1F; break;
                        case 2: bankHi = v & 3; break;
                        default: mbc1Mode = v & 1; break;
                    }
                    break;
                case 2:
                    if (adr < 0x4000)
                    {
                        if ((adr & 0x100) != 0) bankLo = v & 15;
                        else ramOn = (v & 15) == 10;
                    }
                    break;
                case 3:
                    switch (adr >> 13)
                    {
                        case 0: ramOn = (v & 15) == 10; break;
                        case 1: bankLo = v & 0x7F; break;
                        case 2: bankHi = v & 3; rtcSel = hasRtc && v >= 8 && v <= 12 ? v : 0; break;
                        default:
                            if ((v & 1) != 0 && !rtcLatch) Array.Copy(rtc, rtcLat, 5);
                            rtcLatch = (v & 1) != 0;
                            break;
                    }
                    break;
                case 5:
                    switch (adr >> 12)
                    {
                        case 0: case 1: ramOn = (v & 15) == 10; break;
                        case 2: bankLo = v; break;
                        case 3: mbc1Mode = v & 1; break;
                        case 4: case 5: bankHi = v & 15; break;
                    }
                    break;
                default:
                    return;
            }
            Map();
        }

        byte RamRead(int adr)
        {
            CartAccesses++;
            if (!ramOn && mbc != 0 && !ramFixed) return 0xFF;
            if (mbc == 2) return (byte) (cram[adr & 0x1FF] | 0xF0);
            if (mbc == 3 && rtcSel != 0) return rtcLat[rtcSel - 8];
            if (ramBanks == 0) return 0xFF;
            return cram[(RamBank << 13 | (adr & 0x1FFF)) & 0x1FFFF];
        }
        // MBC3's clock: a frame's time (gb_cart.c, gb_rtc_frame)
        long rtcSub;
        void RtcFrame()
        {
            if (!hasRtc || (rtc[4] & 0x40) != 0) return;
            rtcSub += 17556;
            if (rtcSub < 1048576L) return;
            rtcSub -= 1048576L;
            rtc[0] = (byte) ((rtc[0] + 1) & 0x3F);
            if (rtc[0] != 60) return;
            rtc[0] = 0;
            rtc[1] = (byte) ((rtc[1] + 1) & 0x3F);
            if (rtc[1] != 60) return;
            rtc[1] = 0;
            rtc[2] = (byte) ((rtc[2] + 1) & 0x1F);
            if (rtc[2] != 24) return;
            rtc[2] = 0;
            if (++rtc[3] != 0) return;
            if ((rtc[4] & 1) != 0) rtc[4] |= 0x80;
            rtc[4] ^= 1;
        }
        static readonly byte[] RtcMask = { 0x3F, 0x3F, 0x1F, 0xFF, 0xC1 };
        void RamWrite(int adr, byte v)
        {
            CartAccesses++;
            if (!ramOn && mbc != 0 && !ramFixed) return;
            if (mbc == 2) cram[adr & 0x1FF] = (byte) (v & 15);
            else if (mbc == 3 && rtcSel != 0)
            {
                rtc[rtcSel - 8] = (byte) (v & RtcMask[rtcSel - 8]);
                if (rtcSel == 8) rtcSub = 0;
            }
            else if (ramBanks != 0) cram[(RamBank << 13 | (adr & 0x1FFF)) & 0x1FFFF] = v;
        }

        int RomAt(int bank, int off)
        {
            int i = bank << 14 | off;
            return i < rom.Length ? rom[i] : 0xFF;
        }

        public byte Peek(int adr)
        {
            switch (adr >> 13)
            {
                case 0: case 1: return (byte) RomAt(Rom0Bank, adr);
                case 2: case 3: return (byte) RomAt(RomxBank, adr & 0x3FFF);
                case 4: return vram[vbk << 13 | (adr & 0x1FFF)];
                case 5: return RamRead(adr);
                case 6:
                    return (adr & 0x1000) == 0 ? wram[adr & 0xFFF] : wram[svbk << 12 | (adr & 0xFFF)];
                default:
                    if (adr < 0xFE00) return Peek(adr - 0x2000);
                    if (adr < 0xFEA0) return oam[adr - 0xFE00];
                    if (adr < 0xFF00) return 0;
                    if (adr < 0xFF80) return IoRead(adr & 0xFF);
                    if (adr < 0xFFFF) return hram[adr - 0xFF80];
                    return ie;
            }
        }

        void Poke(int adr, byte v)
        {
            switch (adr >> 13)
            {
                case 0: case 1: case 2: case 3: CartWrite(adr, v); break;
                case 4: vram[vbk << 13 | (adr & 0x1FFF)] = v; break;
                case 5: RamWrite(adr, v); break;
                case 6:
                    if ((adr & 0x1000) == 0) wram[adr & 0xFFF] = v;
                    else wram[svbk << 12 | (adr & 0xFFF)] = v;
                    break;
                default:
                    if (adr < 0xFE00) Poke(adr - 0x2000, v);
                    else if (adr < 0xFEA0) oam[adr - 0xFE00] = v;
                    else if (adr < 0xFF00) { }
                    else if (adr < 0xFF80) IoWrite(adr & 0xFF, v);
                    else if (adr < 0xFFFF) hram[adr - 0xFF80] = v;
                    else ie = v;
                    break;
            }
        }

        static readonly byte[] SndMask = {
            0x80, 0x3F, 0x00, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF, 0x9F, 0xFF, 0xBF, 0xFF,
            0xFF, 0x00, 0x00, 0xBF, 0x00, 0x00, 0x70, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

        byte P1()
        {
            int sel = io[0] & 0x30, low = 15;
            if ((sel & 0x10) == 0) low &= ~(keys & 15);
            if ((sel & 0x20) == 0) low &= ~(keys >> 4);
            return (byte) (0xC0 | sel | low);
        }

        public void SetKeys(byte k)
        {
            byte before = P1();
            keys = k;
            if ((before & ~P1() & 15) != 0) io[0x0F] |= 0x10;
        }

        int Mode()
        {
            if (!lcdOn) return 0;
            if (line >= 144) return 1;
            if (dot < 80) return 2;
            if (dot < 252) return 3;
            return 0;
        }
        int LycLy()
        {
            return line != 153 ? line : dot < 4 ? 153 : dot < 12 ? -1 : 0;
        }
        int Ly()
        {
            // (line 153 reads 0 after its first machine cycle)
            return !lcdOn || (line == 153 && dot >= 4) ? 0 : line;
        }

        byte IoRead(int r)
        {
            switch (r)
            {
                case 0x00: return P1();
                case 0x02: return (byte) (io[2] | 0x7E);
                case 0x04: return (byte) (div >> 8);
                case 0x07: return (byte) (io[7] | 0xF8);
                case 0x0F: return (byte) (io[0x0F] | 0xE0);
                case 0x26: return (byte) ((io[0x26] & 0x80) | 0x70);
                case 0x41:
                    return (byte) (0x80 | (io[0x41] & 0x78) | (lcdOn && LycLy() == io[0x45] ? 4 : 0) | Mode());
                case 0x44: return (byte) Ly();
                case 0x4D: return cgb ? (byte) (0x7E | (dbl ? 0x80 : 0) | (key1 & 1)) : (byte) 0xFF;
                case 0x4F: return cgb ? (byte) (0xFE | vbk) : (byte) 0xFF;
                case 0x55: return 0xFF;     // (every DMA done at once)
                case 0x68: return cgb ? (byte) (io[r] | 0x40) : (byte) 0xFF;
                case 0x69: return cgb ? bcp[io[0x68] & 63] : (byte) 0xFF;
                case 0x6A: return cgb ? (byte) (io[r] | 0x40) : (byte) 0xFF;
                case 0x6B: return cgb ? ocp[io[0x6A] & 63] : (byte) 0xFF;
                case 0x70: return cgb ? (byte) (0xF8 | svbk) : (byte) 0xFF;
            }
            if (r >= 0x10 && r < 0x30) return (byte) (io[r] | SndMask[r - 0x10]);
            if (r >= 0x30 && r < 0x4C) return io[r];
            if (r == 0x01 || r == 0x05 || r == 0x06) return io[r];
            if (cgb && (r == 0x51 || r == 0x52 || r == 0x53 || r == 0x54 || r == 0x6C || (r >= 0x72 && r <= 0x77))) return io[r];
            return 0xFF;
        }

        void IoWrite(int r, byte v)
        {
            switch (r)
            {
                case 0x00:
                    {
                        byte before = P1();
                        io[0] = (byte) (v & 0x30);
                        if ((before & ~P1() & 15) != 0) io[0x0F] |= 0x10;
                        return;
                    }
                case 0x02:
                    io[2] = (byte) (v & 0x83);
                    serialLeft = (v & 0x81) == 0x81 ? 1024 : 0;
                    return;
                case 0x04:
                    TimerSet(0);
                    return;
                case 0x05:
                    io[5] = v;
                    tima = 0;
                    return;
                case 0x07:
                    {
                        bool was = TimerSignal();
                        io[7] = (byte) (v & 7);
                        if (was && !TimerSignal()) TimaInc();
                        return;
                    }
                case 0x0F:
                    io[0x0F] = (byte) (v & 0x1F);
                    return;
                case 0x40:
                    {
                        bool on = (v & 0x80) != 0;
                        if (on && !lcdOn) { lcdOn = true; line = 0; dot = 4; statLine = false; }
                        else if (!on && lcdOn) { lcdOn = false; line = 0; dot = 0; offDots = 0; }
                        io[0x40] = v;
                        return;
                    }
                case 0x41:
                    io[0x41] = (byte) (v & 0x78);
                    return;
                case 0x44:
                    return;
                case 0x46:
                    {
                        io[0x46] = v;
                        int src = v << 8;
                        if (src >= 0xE000) src -= 0x2000;
                        for (int i = 0; i < 0xA0; i++) oam[i] = Peek(src + i);
                        return;
                    }
                case 0x4D:
                    // (written on a DMG too: STOP goes on after it, as in the plugins - gb_cpu.c)
                    key1 = v;
                    io[r] = v;
                    return;
                case 0x4F:
                    if (cgb) vbk = v & 1;
                    return;
                case 0x55:
                    if (cgb) Hdma(v);
                    return;
                case 0x69:
                    if (cgb)
                    {
                        bcp[io[0x68] & 63] = v;
                        if ((io[0x68] & 0x80) != 0) io[0x68] = (byte) (0x80 | ((io[0x68] + 1) & 63));
                    }
                    return;
                case 0x6B:
                    if (cgb)
                    {
                        ocp[io[0x6A] & 63] = v;
                        if ((io[0x6A] & 0x80) != 0) io[0x6A] = (byte) (0x80 | ((io[0x6A] + 1) & 63));
                    }
                    return;
                case 0x68: case 0x6A:
                    io[r] = (byte) (v & 0xBF);
                    return;
                case 0x70:
                    if (cgb)
                    {
                        int n = v & 7;
                        if (n == 0) n = 1;
                        if (n != svbk) { svbk = n; svbkN++; }
                    }
                    return;
            }
            io[r] = v;
        }

        // every DMA done at once, as the plugin does (gbf_hw.c, gbc_dma); a
        // write with bit 7 clear while an HBlank one would still be going
        // stops it
        void Hdma(byte v)
        {
            if ((v & 0x80) == 0 && hdmaOn)
            {
                hdmaOn = false;
                if (lcdOn && Frames == hdmaFrame && SinceVbl() < hdmaEnd) return;     // (a stop)
            }
            int src = (io[0x51] << 8 | io[0x52]) & 0xFFF0;
            int dst = 0x8000 | ((io[0x53] << 8 | io[0x54]) & 0x1FF0);
            int n = ((v & 0x7F) + 1) * 16;
            for (int i = 0; i < n; i++)
                vram[vbk << 13 | ((dst + i) & 0x1FFF)] = Peek((src + i) & 0xFFFF);
            src = (src + n) & 0xFFFF;
            dst = (dst + n) & 0x1FFF;
            io[0x51] = (byte) (src >> 8); io[0x52] = (byte) src;
            io[0x53] = (byte) (dst >> 8); io[0x54] = (byte) dst;
            if ((v & 0x80) != 0 && lcdOn)
            {
                hdmaOn = true;
                hdmaFrame = Frames;
                // (from the next line's horizontal blank: line 0's in the vertical blank)
                hdmaEnd = Math.Max(SinceVbl(), 10 * 456) + ((v & 0x7F) + 2) * 456;
                return;
            }
            // (the CPU waits while it copies: 8 machine cycles for 16 bytes at the normal speed)
            for (int i = 0; i < n / 16 * (dbl ? 16 : 8); i++) Tick();
        }

        // dots since the last vertical blank's start (Frames counts from it)
        int SinceVbl()
        {
            return (line >= 144 ? line - 144 : line + 10) * 456 + dot;
        }

        // ---- the timer ----
        static readonly int[] TacBit = { 9, 3, 5, 7 };
        bool TimerSignal()
        {
            return (io[7] & 4) != 0 && (div >> TacBit[io[7] & 3] & 1) != 0;
        }
        void TimaInc()
        {
            if (++io[5] == 0) tima = 1;
        }
        void TimerSet(int v)
        {
            bool was = TimerSignal();
            div = (ushort) v;
            if (was && !TimerSignal()) TimaInc();
        }

        // one machine cycle of everything but the CPU
        void Tick()
        {
            if (tima != 0)
            {
                tima = 0;
                io[5] = io[6];
                io[0x0F] |= 4;
            }
            // (at the Color's double speed the timer and DIV still count at
            // the normal speed's rate, as gbcswan has them: gb_cpu.c)
            if (!dbl || (half ^= true)) TimerSet((div + 4) & 0xFFFF);
            if (serialLeft > 0 && --serialLeft == 0)
            {
                io[1] = 0xFF;
                io[2] &= 0x7F;
                io[0x0F] |= 8;
            }
            int dots = dbl ? 2 : 4;
            if (!lcdOn)
            {
                offDots += dots;
                if (offDots >= 70224) { offDots -= 70224; FrameEnd(); }
                statLine = false;
                return;
            }
            dot += dots;
            if (dot >= 456)
            {
                dot -= 456;
                line++;
                if (line == 154) line = 0;
                if (line == 144)
                {
                    io[0x0F] |= 1;
                    FrameEnd();
                }
            }
            int mode = Mode();
            int s = io[0x41];
            // (LYC is compared with 0 from line 153's third machine cycle, as the plugin has it)
            bool sig = ((s & 0x40) != 0 && LycLy() == io[0x45])
                || (mode == 0 && (s & 0x08) != 0) || (mode == 1 && (s & 0x10) != 0) || (mode == 2 && (s & 0x20) != 0)
                || (line == 144 && dot < 4 * 2 && (s & 0x20) != 0);
            if (sig && !statLine) io[0x0F] |= 2;
            statLine = sig;
        }

        void FrameEnd()
        {
            frameDone = true;
            Frames++;
            if (dbl) DblFrames++;
            RtcFrame();
            if (cgb && !WramMapped)
            {
                int n = svbkN;
                wmapRun = n != 0 ? wmapRun + 1 : 0;
                if (n >= 4 || wmapRun >= 8) WramMapped = true;
            }
            svbkN = 0;
        }

        // ---- the CPU (src/ggswan/gb/core/gb_cpu.c) ----
        byte Rd(int adr) { Tick(); return Peek(adr & 0xFFFF); }
        void Wr(int adr, byte v) { Tick(); Poke(adr & 0xFFFF, v); }
        void Idle() { Tick(); }
        byte Imm8() { return Rd(pc++); }
        int Imm16() { int lo = Imm8(); return lo | Imm8() << 8; }
        // (for GB2WSC: pushes and pops with the stack in the cartridge's
        // RAM and elsewhere, accesses to the cartridge's RAM)
        public long StackCart, StackOther, CartAccesses;
        // (and for gbcswan's images: pushes and pops with the stack at
        // D000h-DFFFh, the frames at the Color's double speed)
        public long StackWram, DblFrames;
        void StackAt() { if ((sp & 0xE000) == 0xA000) StackCart++; else { StackOther++; if (sp >= 0xD000 && sp <= 0xE000) StackWram++; } }
        void Push16(int v) { StackAt(); sp--; Wr(sp, (byte) (v >> 8)); sp--; Wr(sp, (byte) v); }
        int Pop16() { StackAt(); int lo = Rd(sp++); return lo | Rd(sp++) << 8; }
        int BC { get { return b << 8 | c; } }
        int DE { get { return d << 8 | e; } }
        int HL { get { return h << 8 | l; } set { h = (byte) (value >> 8); l = (byte) value; } }

        byte GetR(int r)
        {
            switch (r)
            {
                case 0: return b;
                case 1: return c;
                case 2: return d;
                case 3: return e;
                case 4: return h;
                case 5: return l;
                case 6: return Rd(HL);
                default: return a;
            }
        }
        void SetR(int r, byte v)
        {
            switch (r)
            {
                case 0: b = v; break;
                case 1: c = v; break;
                case 2: d = v; break;
                case 3: e = v; break;
                case 4: h = v; break;
                case 5: l = v; break;
                case 6: Wr(HL, v); break;
                default: a = v; break;
            }
        }
        int GetRp(int p)
        {
            switch (p)
            {
                case 0: return BC;
                case 1: return DE;
                case 2: return HL;
                default: return sp;
            }
        }
        void SetRp(int p, int v)
        {
            v &= 0xFFFF;
            switch (p)
            {
                case 0: b = (byte) (v >> 8); c = (byte) v; break;
                case 1: d = (byte) (v >> 8); e = (byte) v; break;
                case 2: HL = v; break;
                default: sp = (ushort) v; break;
            }
        }
        bool Cond(int cc)
        {
            switch (cc)
            {
                case 0: return (f & 0x80) == 0;
                case 1: return (f & 0x80) != 0;
                case 2: return (f & 0x10) == 0;
                default: return (f & 0x10) != 0;
            }
        }
        void Alu(int op, int v)
        {
            int x = a, cy = (f & 0x10) != 0 ? 1 : 0, r;
            switch (op)
            {
                case 0: case 1:
                    if (op == 0) cy = 0;
                    r = x + v + cy;
                    f = (byte) (((r & 0xFF) != 0 ? 0 : 0x80) | (((x & 15) + (v & 15) + cy) > 15 ? 0x20 : 0) | (r > 0xFF ? 0x10 : 0));
                    a = (byte) r;
                    break;
                case 2: case 3: case 7:
                    if (op != 3) cy = 0;
                    r = x - v - cy;
                    f = (byte) (0x40 | ((r & 0xFF) != 0 ? 0 : 0x80) | ((x & 15) < (v & 15) + cy ? 0x20 : 0) | (r < 0 ? 0x10 : 0));
                    if (op != 7) a = (byte) r;
                    break;
                case 4: a &= (byte) v; f = (byte) ((a != 0 ? 0 : 0x80) | 0x20); break;
                case 5: a ^= (byte) v; f = (byte) (a != 0 ? 0 : 0x80); break;
                default: a |= (byte) v; f = (byte) (a != 0 ? 0 : 0x80); break;
            }
        }
        byte Inc8(byte v)
        {
            v++;
            f = (byte) ((f & 0x10) | (v != 0 ? 0 : 0x80) | ((v & 15) != 0 ? 0 : 0x20));
            return v;
        }
        byte Dec8(byte v)
        {
            v--;
            f = (byte) ((f & 0x10) | 0x40 | (v != 0 ? 0 : 0x80) | ((v & 15) == 15 ? 0x20 : 0));
            return v;
        }
        int SpPlus(int ev)
        {
            int s = sp;
            f = (byte) ((((s & 15) + (ev & 15)) > 15 ? 0x20 : 0) | (((s & 0xFF) + ev) > 0xFF ? 0x10 : 0));
            return (s + (sbyte) (byte) ev) & 0xFFFF;
        }
        void OpCb(int op)
        {
            int r = op & 7, y = (op >> 3) & 7;
            int v = GetR(r), cy;
            switch (op >> 6)
            {
                case 0:
                    switch (y)
                    {
                        case 0: cy = v >> 7; v = (v << 1 | cy) & 0xFF; break;
                        case 1: cy = v & 1; v = v >> 1 | cy << 7; break;
                        case 2: cy = v >> 7; v = (v << 1 | ((f & 0x10) != 0 ? 1 : 0)) & 0xFF; break;
                        case 3: cy = v & 1; v = v >> 1 | ((f & 0x10) != 0 ? 0x80 : 0); break;
                        case 4: cy = v >> 7; v = (v << 1) & 0xFF; break;
                        case 5: cy = v & 1; v = (v & 0x80) | v >> 1; break;
                        case 6: cy = 0; v = ((v << 4) | (v >> 4)) & 0xFF; break;
                        default: cy = v & 1; v >>= 1; break;
                    }
                    f = (byte) ((v != 0 ? 0 : 0x80) | (cy != 0 ? 0x10 : 0));
                    SetR(r, (byte) v);
                    break;
                case 1:
                    f = (byte) ((f & 0x10) | 0x20 | ((v >> y & 1) != 0 ? 0 : 0x80));
                    break;
                case 2:
                    SetR(r, (byte) (v & ~(1 << y)));
                    break;
                default:
                    SetR(r, (byte) (v | 1 << y));
                    break;
            }
        }

        void Interrupt()
        {
            ime = false;
            Idle();
            Idle();
            sp--;
            Wr(sp, (byte) (pc >> 8));
            int pend = ie & io[0x0F] & 0x1F;
            sp--;
            Wr(sp, (byte) pc);
            if (pend == 0) pc = 0;
            else
            {
                int n = 0;
                while ((pend >> n & 1) == 0) n++;
                io[0x0F] &= (byte) ~(1 << n);
                pc = (ushort) (0x40 + n * 8);
            }
            Idle();
            Rec.Interrupt();
        }

        public void RunFrame()
        {
            frameDone = false;
            long guard = 0;
            while (!frameDone && !Locked && guard++ < 200000) Step();
        }

        void Step()
        {
            if (stopped)
            {
                Idle();
                if (keys != 0) stopped = false;
                return;
            }
            if (halted)
            {
                Idle();
                if ((ie & io[0x0F] & 0x1F) == 0) return;
                halted = false;
            }
            // (the plugin takes an interrupt between blocks, at the dispatcher)
            bool start = Rec.Before(pc);
            if (ime && (ie & io[0x0F] & 0x1F) != 0 && start)
            {
                Interrupt();
                return;
            }
            if (eiDelay)
            {
                eiDelay = false;
                ime = true;
            }
            int pc0 = pc;
            mapChanged = false;
            int op = Rd(pc);
            int cb = Peek((pc + 1) & 0xFFFF);
            if (haltBug) haltBug = false;
            else pc++;
            if (pc0 < 0x8000)
            {
                int pt = BlockRecorder.Pointer(op, cb);
                if (pt != 0) Rec.Access(pc0, pt == 1 ? h : pt == 2 ? b : d);
            }
            Exec(op);
            Rec.After(op, cb, pc0, BlockRecorder.Len(op), pc, mapChanged);
        }

        void Exec(int op)
        {
            int y = (op >> 3) & 7, z = op & 7, p = (op >> 4) & 3;
            int v, w, hl, cy;
            switch (op >> 6)
            {
                case 1:
                    if (op == 0x76)
                    {
                        if (!ime && (ie & io[0x0F] & 0x1F) != 0) haltBug = true;
                        else halted = true;
                    }
                    else SetR(y, GetR(z));
                    return;
                case 2:
                    Alu(y, GetR(z));
                    return;
                case 0:
                    switch (z)
                    {
                        case 0:
                            switch (y)
                            {
                                case 0: return;
                                case 1:
                                    w = Imm16();
                                    Wr(w, (byte) sp);
                                    Wr(w + 1, (byte) (sp >> 8));
                                    return;
                                case 2:     // STOP
                                    pc++;
                                    if ((key1 & 1) != 0)
                                    {
                                        key1 = 0;
                                        if (cgb) dbl = !dbl;
                                        return;
                                    }
                                    stopped = true;
                                    div = 0;
                                    return;
                                case 3:
                                    v = Imm8();
                                    Idle();
                                    pc = (ushort) (pc + (sbyte) (byte) v);
                                    return;
                                default:
                                    v = Imm8();
                                    if (Cond(y - 4))
                                    {
                                        Idle();
                                        pc = (ushort) (pc + (sbyte) (byte) v);
                                    }
                                    return;
                            }
                        case 1:
                            if ((op & 8) == 0) SetRp(p, Imm16());
                            else
                            {
                                hl = HL;
                                w = GetRp(p);
                                f = (byte) ((f & 0x80) | (((hl & 0xFFF) + (w & 0xFFF)) > 0xFFF ? 0x20 : 0) | (hl + w > 0xFFFF ? 0x10 : 0));
                                HL = (hl + w) & 0xFFFF;
                                Idle();
                            }
                            return;
                        case 2:
                            switch (y)
                            {
                                case 0: Wr(BC, a); return;
                                case 1: a = Rd(BC); return;
                                case 2: Wr(DE, a); return;
                                case 3: a = Rd(DE); return;
                                case 4: hl = HL; Wr(hl, a); HL = (hl + 1) & 0xFFFF; return;
                                case 5: hl = HL; a = Rd(hl); HL = (hl + 1) & 0xFFFF; return;
                                case 6: hl = HL; Wr(hl, a); HL = (hl - 1) & 0xFFFF; return;
                                default: hl = HL; a = Rd(hl); HL = (hl - 1) & 0xFFFF; return;
                            }
                        case 3:
                            SetRp(p, GetRp(p) + ((op & 8) != 0 ? 0xFFFF : 1));
                            Idle();
                            return;
                        case 4: SetR(y, Inc8(GetR(y))); return;
                        case 5: SetR(y, Dec8(GetR(y))); return;
                        case 6: SetR(y, Imm8()); return;
                        default:
                            switch (y)
                            {
                                case 0: cy = a >> 7; a = (byte) (a << 1 | cy); f = (byte) (cy != 0 ? 0x10 : 0); return;
                                case 1: cy = a & 1; a = (byte) (a >> 1 | cy << 7); f = (byte) (cy != 0 ? 0x10 : 0); return;
                                case 2: cy = a >> 7; a = (byte) (a << 1 | ((f & 0x10) != 0 ? 1 : 0)); f = (byte) (cy != 0 ? 0x10 : 0); return;
                                case 3: cy = a & 1; a = (byte) (a >> 1 | ((f & 0x10) != 0 ? 0x80 : 0)); f = (byte) (cy != 0 ? 0x10 : 0); return;
                                case 4:
                                    {
                                        int x = a, adj = 0, c2 = f & 0x10;
                                        if ((f & 0x40) != 0)
                                        {
                                            if ((f & 0x20) != 0) adj |= 0x06;
                                            if (c2 != 0) adj |= 0x60;
                                            x -= adj;
                                        }
                                        else
                                        {
                                            if ((f & 0x20) != 0 || (x & 15) > 9) adj |= 0x06;
                                            if (c2 != 0 || x > 0x99) { adj |= 0x60; c2 = 0x10; }
                                            x += adj;
                                        }
                                        a = (byte) x;
                                        f = (byte) ((f & 0x40) | (a != 0 ? 0 : 0x80) | c2);
                                        return;
                                    }
                                case 5: a = (byte) ~a; f |= 0x60; return;
                                case 6: f = (byte) ((f & 0x80) | 0x10); return;
                                default: f = (byte) ((f & 0x90) ^ 0x10); return;
                            }
                    }
            }
            switch (z)
            {
                case 0:
                    if (y < 4)
                    {
                        Idle();
                        if (Cond(y)) { pc = (ushort) Pop16(); Idle(); }
                    }
                    else if (y == 4) { v = Imm8(); Wr(0xFF00 | v, a); }
                    else if (y == 6) { v = Imm8(); a = Rd(0xFF00 | v); }
                    else if (y == 5) { v = Imm8(); w = SpPlus(v); Idle(); Idle(); sp = (ushort) w; }
                    else { v = Imm8(); HL = SpPlus(v); Idle(); }
                    return;
                case 1:
                    if ((op & 8) == 0)
                    {
                        w = Pop16();
                        switch (p)
                        {
                            case 0: b = (byte) (w >> 8); c = (byte) w; break;
                            case 1: d = (byte) (w >> 8); e = (byte) w; break;
                            case 2: HL = w; break;
                            default: a = (byte) (w >> 8); f = (byte) (w & 0xF0); break;
                        }
                    }
                    else if (p == 0) { pc = (ushort) Pop16(); Idle(); }
                    else if (p == 1) { pc = (ushort) Pop16(); Idle(); ime = true; }
                    else if (p == 2) pc = (ushort) HL;
                    else { sp = (ushort) HL; Idle(); }
                    return;
                case 2:
                    if (y < 4) { w = Imm16(); if (Cond(y)) { Idle(); pc = (ushort) w; } }
                    else if (y == 4) Wr(0xFF00 | c, a);
                    else if (y == 6) a = Rd(0xFF00 | c);
                    else if (y == 5) { w = Imm16(); Wr(w, a); }
                    else { w = Imm16(); a = Rd(w); }
                    return;
                case 3:
                    if (y == 0) { w = Imm16(); Idle(); pc = (ushort) w; }
                    else if (y == 1) OpCb(Imm8());
                    else if (y == 6) { ime = false; eiDelay = false; }
                    else if (y == 7) { if (!ime) eiDelay = true; }
                    else Lock(op);
                    return;
                case 4:
                    if (y < 4) { w = Imm16(); if (Cond(y)) { Idle(); Push16(pc); pc = (ushort) w; } }
                    else Lock(op);
                    return;
                case 5:
                    if ((op & 8) == 0)
                    {
                        Idle();
                        switch (p)
                        {
                            case 0: Push16(BC); break;
                            case 1: Push16(DE); break;
                            case 2: Push16(HL); break;
                            default: Push16(a << 8 | f); break;
                        }
                    }
                    else if (p == 0) { w = Imm16(); Idle(); Push16(pc); pc = (ushort) w; }
                    else Lock(op);
                    return;
                case 6:
                    Alu(y, Imm8());
                    return;
                default:
                    Idle();
                    Push16(pc);
                    pc = (ushort) (y * 8);
                    return;
            }
        }
    }

    // the static walk (tools/gb_scan.py's first tier): the ROM followed from
    // 0100h and the interrupts' addresses, by jumps, calls, RSTs, both ways
    // of a conditional jump, and the bank a constant written to 2000h-3FFFh
    // selects. Measured, its blocks cost more than they give (they fill the
    // plugin's table): off unless asked for.
    public static class StaticWalk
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

        public static List<uint> Blocks(byte[] rom)
        {
            int banks = Math.Max(2, (rom.Length + 0x3FFF) >> 14);
            Func<int, int, int> at = (bank, p) =>
            {
                int i = p < 0x4000 ? p : p < 0x8000 ? bank * 0x4000 + p - 0x4000 : -1;
                return i >= 0 && i < rom.Length ? rom[i] : -1;
            };
            var starts = new List<uint>();
            var seen = new HashSet<long>();
            var todo = new LongQueue();
            Action<int, int> add = (p, bank) =>
            {
                if (p >= 0x8000) return;
                int bk = p < 0x4000 ? 0 : bank;
                if (bk <= 0 && p >= 0x4000) return;
                if (bk >= banks) return;
                long k = (long) bk << 16 | (uint) p;
                if (seen.Add(k)) { starts.Add((uint) (p | (bk + 1) << 16)); todo.Enqueue(k); }
            };
            add(0x100, 0);
            foreach (int vct in new int[] { 0x40, 0x48, 0x50, 0x58, 0x60 }) add(vct, 0);
            while (todo.Count > 0)
            {
                long k = todo.Dequeue();
                int bank = (int) (k >> 16), p = (int) (k & 0xFFFF);
                int cur = bank, av = -1;
                long hlv = -1;
                for (int n = 0; n < 4096; n++)
                {
                    int op = at(bank, p);
                    if (op < 0 || Illegal(op)) break;
                    int ln = Len[op];
                    int b1 = ln > 1 ? at(bank, p + 1) : 0, b2 = ln > 2 ? at(bank, p + 2) : 0;
                    if (b1 < 0 || b2 < 0) break;
                    int nn = b1 | b2 << 8, nxt = p + ln;
                    if (op == 0x3E) av = b1;
                    else if (op == 0xAF) av = 0;
                    else if (op == 0x21) hlv = nn;
                    else if (op == 0xEA && nn >= 0x2000 && nn < 0x4000 && av >= 0) cur = Math.Max(1, av & 0x7F);
                    else if (op == 0x77 && hlv >= 0x2000 && hlv < 0x4000 && av >= 0) cur = Math.Max(1, av & 0x7F);
                    else if (op == 0x36 && hlv >= 0x2000 && hlv < 0x4000) cur = Math.Max(1, b1 & 0x7F);
                    else
                    {
                        if ((op >= 0x78 && op <= 0x7F) || (op >= 0x80 && op < 0xB8) || op == 0x3C || op == 0x3D || op == 0x0A || op == 0x1A
                            || op == 0x2A || op == 0x3A || op == 0xF0 || op == 0xFA || op == 0xF2 || op == 0xF1 || op == 0xC6 || op == 0xCE
                            || op == 0xD6 || op == 0xDE || op == 0xE6 || op == 0xEE || op == 0xF6 || op == 0x07 || op == 0x0F || op == 0x17
                            || op == 0x1F || op == 0x2F || op == 0x27 || (op == 0xCB && (b1 & 7) == 7)) av = -1;
                        if ((op >= 0x60 && op <= 0x6F) || op == 0x22 || op == 0x2A || op == 0x32 || op == 0x3A || op == 0x23 || op == 0x2B
                            || op == 0x29 || op == 0x09 || op == 0x19 || op == 0x39 || op == 0xE1 || op == 0xF8 || op == 0x2C || op == 0x2D
                            || op == 0x24 || op == 0x25 || op == 0x2E || op == 0x26) hlv = -1;
                    }
                    if (op == 0xC3 || op == 0xCD || op == 0xC2 || op == 0xCA || op == 0xD2 || op == 0xDA || op == 0xC4 || op == 0xCC || op == 0xD4 || op == 0xDC)
                    {
                        int tb = nn >= 0x4000 && p >= 0x4000 && cur == bank ? bank : cur;
                        if (nn >= 0x4000 && p < 0x4000 && cur == 0) tb = -1;
                        if (tb >= 0) add(nn, tb);
                        if (op == 0xC3) break;
                        add(nxt, bank);
                        if (op == 0xCD || op == 0xC4 || op == 0xCC || op == 0xD4 || op == 0xDC) { av = -1; hlv = -1; }
                    }
                    else if (op == 0x18 || op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38)
                    {
                        add((nxt + (sbyte) (byte) b1) & 0xFFFF, bank);
                        if (op == 0x18) break;
                        add(nxt, bank);
                    }
                    else if ((op & 0xC7) == 0xC7) { add(op & 0x38, 0); add(nxt, bank); av = -1; hlv = -1; }
                    else if (op == 0xC9 || op == 0xD9 || op == 0xE9) break;
                    else if (op == 0xC0 || op == 0xC8 || op == 0xD0 || op == 0xD8 || op == 0x76 || op == 0x10) add(nxt, bank);
                    else if (op == 0xFB)
                    {
                        int o2 = at(bank, nxt);
                        if (o2 >= 0 && !Illegal(o2)) add(nxt + Len[o2], bank);
                    }
                    p = nxt;
                    if (p >= 0x8000 || (p == 0x4000 && bank == 0)) break;
                }
            }
            // (bank 0's first, then the others)
            starts.Sort((x, y2) =>
            {
                int ax = (x & 0xFFFF) >= 0x4000 ? 1 : 0, ay = (y2 & 0xFFFF) >= 0x4000 ? 1 : 0;
                if (ax != ay) return ax - ay;
                return x.CompareTo(y2);
            });
            return starts;
        }
    }
}
